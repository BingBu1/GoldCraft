// SPDX-License-Identifier: GPL-3.0-or-later
// Use the client implementation with an engine adapter and a real GL context.
// Arguments: absolute FreeImage.dll, UtilThreadTask.dll, Renderer_AVX2.dll paths.
#include "../../native/csol/client/scenario/core/ammo_enchant.cpp"
#include <GLFW/glfw3.h>
#include <cstdio>
#include <cstdlib>
#include <sstream>

namespace
{
using namespace csol::client;
namespace w = csol::scenario::enchant;
unsigned assertions{}, cleaned{}, modelReads{}, laserReads{}, laserDraws{};
float lastStart{}, lastWidth{};
event_api_t laserEvents{};
cl_entity_t localView{}, players[33]{};
model_t models[14]{};
TEMPENTITY green{};
BEAM hex[6]{};
unsigned ends{};
float spokeWidths[6]{}, spokeLight[6]{};
std::array<std::array<float, 3>, 6> tips{};
metahook_api_t host{};
pfnUserMsgHook handler{};
cvar_t capability{};
HINTERFACEMODULE plugin{};

void Check(bool ok, const char* label)
{
    if (!ok) { std::fprintf(stderr, "FAIL %s\n", label); std::exit(1); }
    ++assertions;
}
void Send(w::Packet packet)
{
    auto wire = w::Encode(packet);
    Check(handler(w::Message, int(wire.size), wire.bytes.data()) == 1, "message accepted");
}
namespace ray = w::ray;
efx_api_t rayFx{};
BEAM beams[150]{};
unsigned starts{}, pushes{}, pops{}, traced{}, muzzleUpdates{}, muzzleStops{}, modelQueries{};
int followed{}, staged{};
float seconds{10}, yaw{};
bool absent{};
void Ray(const ray::Volley& volley)
{
    auto payload = ray::Encode(volley);
    Check(handler(w::Message, int(payload.size), payload.bytes.data()) == 1, "volley accepted");
}

void SetupRay()
{
    auto sprite = [](int id, const char* name, int frames)
    {
        auto& model = models[id];
        model.type = mod_sprite;
        model.numframes = frames;
        std::strcpy(model.name, name);
    };
    sprite(10, ray::Beam, 5);
    sprite(11, ray::Muzzle, 2);
    sprite(12, ray::Impact, 12);
    sprite(13, w::stage_files::SpritePaths[3], 12);
    rayFx.R_DefaultSprite = [](float* at, int model, float fps) {
        Check(at[0] == -1 && at[1] == 4 && at[2] == 9.5f && model == 13 && fps == 32, "blast position and frames");
        return &green;
    };
    engine.GetClientTime = [] { return seconds; };
    engine.pEfxAPI = &rayFx;
    engine.GetViewAngles = [](float* a) { a[0] = a[2] = 0; a[1] = yaw; };
    engine.pfnAngleVectors = [](const float* a, float* f, float* r, float* u) {
        f[0] = a[1] ? 0.f : 1.f;
        f[1] = a[1] ? 1.f : 0.f;
        f[2] = 0.f;
        r[0] = f[1]; r[1] = -f[0]; r[2] = u[0] = u[1] = 0;
        u[2] = 1;
    };
    rayFx.R_BeamPoints = [](float* from, float* to, int model, float life, float width, float amplitude,
        float brightness, float speed, int start, float fps, float red, float green, float blue)
    {
        if (life == .24f)
        {
            Check(ends < 6 && from[0] == -1 && from[1] == 4 && from[2] == 9.5f &&
                model == 10 && width >= .08f && width <= 1.35f && !amplitude && brightness == 1 &&
                green >= .24f && green <= 1 && red == .52f*green && blue == .12f*green,
                "hex beam parameters");
            spokeWidths[ends] = width;
            spokeLight[ends] = green;
            std::copy_n(to, 3, tips[ends].begin());
            return &hex[ends++];
        }
        Check(model == 10 && life == .15f && (width == 1.2f || width == .6f) && !amplitude &&
            brightness == 1 && speed == 5 && !start && fps == 10 &&
            red == .72f && green == 1 && blue == .11f, "sfpistol, not material tint");
        Check(starts < std::size(beams), "bounded engine leases");
        auto* p = &beams[starts++];
        p->modelIndex = model;
        return p;
    };
    laserEvents.EV_SetUpPlayerPrediction = [](int predict, int local) {
        Check(!predict && local == 1 && !staged, "prediction flags");
        staged = 1;
    };
    laserEvents.EV_PushPMStates = [] { Check(staged++ == 1, "PM push"); ++pushes; };
    laserEvents.EV_SetSolidPlayers = [](int player) {
        Check(staged++ == 2 && (player == 0 || player == 31), "solid owner index");
        followed = player + 1;
    };
    laserEvents.EV_SetTraceHull = [](int hull) { Check(staged++ == 3 && hull == 2, "trace hull"); };
    laserEvents.EV_PlayerTrace = [](float* from, float* to, int flags, int ignore, pmtrace_t* hit) {
        Check(staged == 4 && flags == 2 && ignore == -1, "ordered line trace");
        float d2 = 0;
        for (int axis = 0; axis < 3; ++axis)
        {
            const float delta = to[axis] - from[axis];
            d2 += delta * delta;
            hit->endpos[axis] = from[axis] + delta * .125f;
        }
        Check(std::fabs(std::sqrt(d2) - 8192) < .005f, "8192 ray range");
        ++traced;
    };
    laserEvents.EV_PopPMStates = [] { Check(staged == 4, "PM pop"); staged = 0; ++pops; };
}

void Setup()
{
    SetupRay();
    api = &host;
    host.GetPluginModuleHandleByBaseFileName = [](const char* name)
        { return !std::strcmp(name,"Renderer_AVX2") ? plugin : nullptr; };
    engine.pfnHookUserMsg = [](const char* name, pfnUserMsgHook fn)
    {
        Check(!std::strcmp(name, "GCEnchant") && fn, "message registered");
        handler = fn;
        return 1;
    };
    engine.pfnGetCvarPointer = [](const char*) -> cvar_t* { return nullptr; };
    engine.pfnRegisterVariable = [](const char* name, const char* text, int flags)
    {
        Check((!std::strcmp(name, "_gc_ench") || !std::strcmp(name, "_gc_lsr") || !std::strcmp(name, "_gc_ray") || !std::strcmp(name, "_gc_r26")) && !std::strcmp(text, "1") && flags == FCVAR_USERINFO,
            "version capability");
        capability.flags = flags;
        return &capability;
    };
    engine.Cvar_SetValue = [](const char* key, float value)
        { Check((!std::strcmp(key, "_gc_ench") || !std::strcmp(key, "_gc_lsr") || !std::strcmp(key, "_gc_ray") || !std::strcmp(key, "_gc_r26")) && value == 1, "capability set"); };
    engine.GetLocalPlayer = [] { return players + 1; };
    engine.GetViewModel = [] { return &localView; };
    engine.GetEntityByIndex = [](int id)
    {
        Check(id >= 0 && id <= 32, "only valid world and player indices");
        return players + id;
    };
    studio.GetModelByIndex = [](int id)
    {
        Check(id > 0 && id < int(std::size(models)), "only host model indices");
        ++modelReads;
        return models + id;
    };
    for (int i = 1; i <= 32; ++i)
    {
        players[i].index = i;
        players[i].player = true;
        players[i].model = &models[1];
        players[i].curstate.weaponmodel = 3;
    }
    localView.model = &models[2];
    players[0].model = &models[0];
    models[9].type = mod_sprite;
    models[9].numframes = 20;
    std::strcpy(models[9].name, w::LaserSprite);
    engine.pEventAPI = &laserEvents;
    laserEvents.EV_FindModelIndex = [](const char* name) {
        ++modelQueries;
        if (!std::strcmp(name, ray::Beam)) return absent ? 0 : 10;
        if (!std::strcmp(name, ray::Muzzle)) return 11;
        if (!std::strcmp(name, ray::Impact)) return 12;
        if (!std::strcmp(name, w::stage_files::SpritePaths[3])) return 13;
        Check(!std::strcmp(name, w::LaserSprite), "laser precache lookup");
        ++laserReads;
        return 9;
    };
    engine.hudGetModelByIndex = [](int index) {
        Check(index >= 9 && index <= 13, "server sprite index");
        return &models[index];
    };
}
struct CueRecord
{
    const char* path{};
    float volume{};
    int pitch{};
    unsigned count{};
} heard;

w::Packet Demo(int id, int mode, int model = 2)
{
    w::Packet p{w::Kind::Preview};
    p.id = id;
    p.previewMode = mode;
    p.viewmodel = (mode & 1) ? model : 0;
    return p;
}

struct FollowUp
{
    int id, sample, milliseconds;
    w::audio::Cue cue;
};
constexpr FollowUp followUps[]{
    {1, 28, 880, w::audio::Strike},
    {3, 29, 1120, w::audio::Rupture},
    {5, 26, 1690, w::audio::Collapse},
    {9, 27, 1080, w::audio::Detonation}
};

// Use a deterministic 64 Hz clock for all cue boundaries. The integration
// check below separately drives the real message, GL and audio consumers.
void Timeline(const w::Packet& packet)
{
    constexpr float fuse[]{.30f, .90f, 1.34f, 1.67f, 1.90f, 2.10f};
    constexpr int pitches[]{100, 109, 115, 119, 123, 100};
    const FollowUp* second = nullptr;
    for (const auto& event : followUps)
        if (event.id == packet.id) second = &event;
    preview::Playback p;
    p.Start(packet, 2, true);
    const bool visible = packet.previewMode & 1;
    const bool audible = packet.previewMode & 2;
    const bool bomb = packet.id == 24;
    const int total = !audible ? 0 : bomb ? 6 : second ? 2 : 1;
    int played = 0;
    for (int frame = 0; frame <= 154; ++frame)
    {
        const float seconds = frame / 64.f;
        const auto cue = p.Tick(frame ? 1.f / 64 : 0);
        if (seconds >= 2.4f)
        {
            Check(!p.id && !p.mode && !p.model && !p.seconds && !cue.path && !p.nextCue, "preview retired");
            break;
        }
        Check(p.id == packet.id && p.Visible() == visible && p.seconds == seconds &&
            p.OnGun(2) == visible && !p.OnGun(3), "full preview duration");
        const float at = second && played ? second->milliseconds * .001f :
            (played < total ? fuse[played] : 0.f);
        const bool due = played < total && seconds + (visible ? 0.f : .30f) >= at;
        Check(bool(cue.path) == due, "no premature or repeated cues");
        if (!due) continue;
        const auto sample = bomb && played == 5 ? w::audio::Explosion :
            second && played ? second->cue : w::audio::Cues[packet.id];
        const int file = bomb && played == 5 ? 25 : second && played ? second->sample : packet.id >= w::LaserId ? 30 : packet.id;
        char path[40];
        std::snprintf(path, sizeof(path), "goldcraft/ench/e%02d.wav", file);
        Check(!std::strcmp(cue.path, path) && !std::strcmp(cue.path, w::audio::Paths[sample.sample]) &&
            cue.volume == sample.volume && cue.pitch == (bomb ? pitches[played] : 100),
            "distinct sample path, volume and pitch");
        ++played;
    }
    Check(played == total && !p.Tick(.2f).path, "all and only requested cues");
}

void PreviewFrame(int advanceMs = 0)
{
    // The real steady clock still owns dt. Move the preceding timestamp
    // instead of sleeping or writing elapsed time into the playback object.
    lastFrame = advanceMs ? Clock::now() - std::chrono::milliseconds(advanceMs) : Clock::time_point{};
    AmmoEnchantFrame();
}

void Previews(clientdata_t state, const w::Packet& self, const w::Packet& peer, const w::Packet& hud)
{
    engine.pfnPlaySoundByNameAtPitch = [](const char* path, float volume, int pitch)
        { heard = {path, volume, pitch, heard.count + 1}; };
    const auto mask = texture;
    const auto uploads = counts.preparations;
    const auto failures = counts.failures;
    const auto reads = modelReads;
    const auto starts = previews;
    const auto expected = AmmoEnchantHud();
    const auto* original = &draws[1].effect;
    auto local = [] { return AmmoEnchantForModel(&localView, localView.model); };
    auto peerGun = [] { return AmmoEnchantForModel(players + 32, models + 3); };
    auto actual = [&]
    {
        const auto card = AmmoEnchantHud();
        Check(card.active == expected.active && card.slot == self.slots[0] &&
            card.hud == hud.hud && !card.observing && cache.armed == 0x80000001u, "real equipment preserved");
        Check(enchantPrediction.weapon == 28 && enchantPrediction.shot == .80f &&
            enchantPrediction.reload == .71f && enchantPrediction.FreeReload(28) &&
            !enchantPrediction.FreeReload(26), "prediction remains on the real slot");
        Check(peerGun() == &draws[32].effect && cache.players[32].Current().id == 21 &&
            AmmoEnchantForModel(players + 1, models + 3) == original, "third-person effects isolated");
    };
    for (int id = 1; id <= w::Count; ++id)
    for (int mode = 1; mode <= 3; ++mode)
    {
        const auto packet = Demo(id, mode);
        Timeline(packet);
        const bool visible = mode & 1;
        const bool audible = mode & 2;
        const auto count = heard.count;
        const auto phase = draws[1].phase;
        Send(packet);
        Check(audition.id == id && audition.mode == mode && !audition.seconds &&
            heard.count == count && !previewDraw.effect.texture, "receipt starts a clean audition");
        PreviewFrame();
        const auto display = AmmoEnchantHud();
        Check(display.previewId == (visible ? id : 0) && !display.previewTime &&
            (!visible || display.previewStyle == w::DefaultStyle(id)), "local HUD visibility");
        Check(heard.count == count + unsigned(mode == 2), "audio-only immediate, combined waits");
        actual();
        PreviewFrame(320);
        const auto atHit = AmmoEnchantHud();
        Check(audition.seconds >= .30f && audition.seconds < .85f &&
            atHit.previewTime == (visible ? audition.seconds : 0), "impact clock");
        Check(heard.count == count + unsigned(audible), "impact sound mode");
        if (audible)
        {
            const auto cue = w::audio::Cues[id];
            Check(heard.path && !std::strcmp(heard.path, w::audio::Paths[cue.sample]) &&
                heard.pitch == cue.pitch && heard.volume == cue.volume / 255.f, "actual engine sound arguments");
        }
        const auto* model = local();
        Check(model == (visible ? &previewDraw.effect : original) && model->texture == mask &&
            draws[1].phase > phase, "real slot advances while the view is previewed");
        if (visible)
        {
            w::Hud status{};
            if (id == 20) status.flags = w::FinalClip;
            if (id == 21) status.stacks = 15;
            float rows[5][4]{};
            glint::Prepare(rows, {id,4,1}, status, w::DefaultStyle(id), float(previewDraw.phase),
                audition.seconds, id == 22 ? 1.f : 0.f);
            Check(!std::memcmp(rows, model->params, sizeof(rows)) && previewDraw.phase > 0,
                "sample shader parameters match the selected ammunition");
        }
        else Check(!previewDraw.effect.texture && !previewDraw.phase, "sound leaves model untouched");
        MetaRendererStudioEnchant result{};
        Check(Query(&localView, localView.model, 0, "gun.bmp", result) &&
            !std::memcmp(result.params, model->params, sizeof(result.params)), "real Studio callback");
        Check(!Query(&localView, localView.model, 0, "view_skin.bmp", result) &&
            !Query(&localView, localView.model, 0, "view_glove.bmp", result) &&
            !Query(&localView, localView.model, 0, "reticle.bmp", result), "no preview on arms or scope");
        actual();
        PreviewFrame(2500);
        Check(!audition.id && !AmmoEnchantHud().previewId && local() == original &&
            heard.count == count + unsigned(audible), "timeout restores real view, no cue backlog");
        actual();
    }
    Check(previews - starts == w::Count * 3 && modelReads == reads && texture == mask &&
        counts.preparations == uploads && counts.failures == failures && glIsTexture(mask) &&
        glGetError() == GL_NO_ERROR, "all previews reuse the GL mask and model cache");
    std::printf("preview matrix %d x 3, 155 ticks each, engine audio=%u, extra uploads=%u, lookups=%u\n",
        w::Count, heard.count, counts.preparations - uploads, modelReads - reads);

    for (const auto& event : followUps)
    {
        for (int mode : {2, 3})
        {
            const int offset = mode == 2 ? 300 : 0;
            const auto count = heard.count;
            Send(Demo(event.id, mode));
            PreviewFrame(300 - offset + 20);
            Check(heard.count == count + 1 && heard.pitch == 100 &&
                !std::strcmp(heard.path, w::PreviewAudio(event.id).path), "initial playback");
            PreviewFrame(event.milliseconds - 300);
            const auto second = w::PreviewAudio(event.cue);
            Check(heard.count == count + 2 && !std::strcmp(heard.path, second.path) &&
                heard.pitch == 100 && heard.volume == second.volume / 255.f, "second event playback");
            PreviewFrame();
            Check(heard.count == count + 2, "no duplicate second event");
            actual();

            Send(Demo(event.id, mode));
            PreviewFrame(event.milliseconds - offset + 30);
            Check(heard.count == count + 3 && !std::strcmp(heard.path, second.path) &&
                audition.nextCue == 2, "slow frame coalesces both impacts into the latest");
            PreviewFrame();
            Check(heard.count == count + 3, "no delayed first event");

            Send(Demo(event.id, mode));
            PreviewFrame(300 - offset + 20);
            Send(Demo(22, 1));
            PreviewFrame(event.milliseconds - 300);
            Check(heard.count == count + 4 && audition.id == 22,
                "switching previews cancels a pending follow-up");
            Send(Demo(event.id, mode));
            PreviewFrame(300 - offset + 20);
            Check(heard.count == count + 5 && !std::strcmp(heard.path, w::PreviewAudio(event.id).path),
                "switching back starts with the first event");
            actual();
        }
    }

    const auto sounds = heard.count;
    Send(Demo(24, 3));
    PreviewFrame(1430);
    Check(heard.count == sounds + 1 && heard.pitch == 115 && audition.nextCue == 3,
        "a slow frame plays only the latest overdue beep");
    PreviewFrame();
    Check(heard.count == sounds + 1, "coalesced cues do not leak into the next frame");
    PreviewFrame(710);
    Check(heard.count == sounds + 2 && heard.pitch == 100 && audition.nextCue == 6 &&
        !std::strcmp(heard.path, "goldcraft/ench/e25.wav") &&
        std::strcmp(heard.path, w::PreviewAudio(4).path), "coalesced dedicated final explosion");
    Send(Demo(1, 3));
    Send(Demo(22, 1));
    PreviewFrame(350);
    Check(heard.count == sounds + 2 && AmmoEnchantHud().previewId == 22, "replacement cancels prior audio");
    for (auto bad : {Demo(0, 1), Demo(w::Count + 1, 3), Demo(1, 0), Demo(1, 4)})
    {
        auto wire = w::Encode(bad);
        Check(!handler(w::Message, int(wire.size), wire.bytes.data()) && audition.id == 22,
            "malformed preview cannot interrupt the current one");
    }
    auto bad = Demo(3, 2);
    bad.viewmodel = 2;
    auto wire = w::Encode(bad);
    Check(!handler(w::Message, int(wire.size), wire.bytes.data()) && audition.id == 22,
        "audio-only message cannot bind a model");

    {
        AmmoEnchantViewScope scope(&localView);
        localView.model = models + 7;
        MetaRendererStudioEnchant out{};
        Check(local() == &previewDraw.effect && !Query(&localView, localView.model, 0,
            "CSO_HighQ_Hand__Long_512.BMP", out), "substituted model still excludes hand textures");
    }
    Check(!local(), "no preview on an unrelated model");
    localView.model = models + 2;
    Send(Demo(7, 1, 65535));
    PreviewFrame();
    Check(local() == original && AmmoEnchantHud().previewId == 7 && modelReads == reads,
        "unmatched wire model is never resolved");

    Send(Demo(8, 1));
    PreviewFrame();
    state.viewmodel = 4;
    state.m_iId = 26;
    localView.model = models + 4;
    ReadLocalAmmoEnchant(&state);
    PreviewFrame();
    Check(!local() && !audition.model && AmmoEnchantHud().previewId == 8 && !enchantPrediction.weapon,
        "switch clears the sampled gun, keeping only the independent HUD");
    state.viewmodel = 2;
    state.m_iId = 28;
    localView.model = models + 2;
    ReadLocalAmmoEnchant(&state);
    PreviewFrame();
    Check(local() == original && !audition.model, "switching back cannot revive sampled material");
    actual();

    const auto quiet = heard.count;
    for (int interruption : {0,1,2,3})
    {
        Send(Demo(24, 3));
        PreviewFrame();
        auto changed = state;
        if (interruption == 0) changed.deadflag = 2;
        if (interruption == 1) changed.health = 0;
        if (interruption == 2) { changed.iuser1 = 4; changed.iuser2 = 32; }
        ReadLocalAmmoEnchant(interruption == 3 ? nullptr : &changed);
        Send(Demo(9, 2));
        PreviewFrame(320);
        Check(!audition.id && !AmmoEnchantHud().previewId && heard.count == quiet &&
            !enchantPrediction.weapon, "dead, observing or disconnected cannot start or keep a preview");
        Check(interruption == 2 ? local() == &draws[32].effect : !local(), "observer uses the real peer effect");
        ReadLocalAmmoEnchant(&state);
        PreviewFrame();
        Check(local() == original && !audition.id, "return to owner does not resume a preview");
    }

    auto empty = state;
    empty.viewmodel = empty.m_iId = 0;
    ReadLocalAmmoEnchant(&empty);
    Send(Demo(13, 3, 0));
    PreviewFrame(320);
    Check(!local() && !enchantPrediction.weapon && AmmoEnchantHud().previewId == 13 &&
        heard.count == quiet + 1 && peerGun() == &draws[32].effect, "unarmed local HUD and audio only");
    ReadLocalAmmoEnchant(&state);
    Send({w::Kind::Reset, true, true});
    Check(!audition.id && !previewDraw.effect.texture && !ammoEnchantVisible, "settings reset");
    Send(Demo(8, 3));
    PreviewFrame(320);
    Check(!cache.armed && !cache.Equipped() && local() == &previewDraw.effect &&
        !enchantPrediction.FreeReload(28) && !enchantPrediction.weapon && !peerGun(),
        "preview works without owned enchantments and cannot grant free reload");
    PreviewFrame(2500);
    Check(!ammoEnchantVisible && !local() && !audition.id, "last preview detaches idle renderer");

    Send({w::Kind::Reset, true, false});
    Send(Demo(3, 3));
    PreviewFrame(320);
    Check(AmmoEnchantHud().previewId == 3 && !local() && !ammoEnchantVisible &&
        heard.count == quiet + 3 && !audition.model, "glint off leaves HUD and sound available");
    Send({w::Kind::Reset, false, false});
    Send(Demo(6, 2));
    PreviewFrame();
    Check(!audition.id && heard.count == quiet + 3, "feature off cannot begin auditions");

    Send({w::Kind::Reset, true, true});
#if CSOL_RESOURCE_REFRESH
    Send(Demo(3, 3));
    resource_refresh_detail::readsAllowed = false;
    PreviewFrame(320);
    resource_refresh_detail::readsAllowed = true;
    Check(!audition.id && heard.count == quiet + 3 && !ammoEnchantVisible, "resource transaction barrier");
#endif
    Send(Demo(24, 3));
    PreviewFrame();
    ResetAmmoEnchant();
    Check(!audition.id && !previewDraw.effect.texture && !AmmoEnchantHud().previewId &&
        !ammoEnchantVisible && !enchantPrediction.weapon, "map reset cancels the pending preview");
    Send({w::Kind::Reset, true, true});
    Send(Demo(9, 2));
    Check(!audition.id, "new map does not inherit the last owner");
    ReadLocalAmmoEnchant(&state);
    Send(self);
    Send(hud);
    Send(peer);
    PreviewFrame();
    Check(!audition.id && heard.count == quiet + 3 && local() == original && texture == mask &&
        counts.preparations == uploads && glIsTexture(mask) && glGetError() == GL_NO_ERROR,
        "same GL context after map transition");
    actual();
}

void DeathRay(clientdata_t data, w::Packet self)
{
    using namespace csol::client;
    auto frame = [] { seconds += 1.f / 64; AmmoEnchantFrame(); };
    self.active = self.player = 1;
    self.viewmodel = 2;
    self.weaponmodel = 3;
    w::Packet reset{w::Kind::Reset, true, false};
    reset.dual = true;
    Send(reset);
    self.slots[0] = {w::DeathRayId, 4, 1};
    auto peer = self;
    peer.kind = w::Kind::Peer;
    peer.player = 32;
    data.health = 100;
    data.m_iId = 28;
    data.viewmodel = 2;
    data.deadflag = data.iuser1 = data.iuser2 = 0;
    ReadLocalAmmoEnchant(&data);
    Send(self);
    Send(peer);
    localView.attachment[0][0] = 10;
    AmmoEnchantInput(true);
    frame();
    Check(!starts && !death_ray::active, "holding without firing gives no beam");
    const auto resources = modelQueries;
    w::Packet style{w::Kind::Style};
    style.id = 25;
    style.style = {0xFF405C, 0xFFF4DA, 1.72f, 12};
    Send(style);
    Check(cache.styles[25] == style.style, "R16d red material loaded");
    Ray({1, 1});
    for (int i = 0; i < 120; ++i)
    {
        if (i == 60) { yaw = 90; localView.attachment[0][0] = 16; }
        if (i && !(i & 1))
        {
            ray::Volley next{1, 1};
            next.refresh = true;
            Ray(next);
        }
        frame();
        const auto& main = beams[0];
        Check(starts == 1 && main.die == seconds + .15f && main.width == 1.2f &&
            main.brightness == 1 && !main.flags, "held ray does not fade or multiply");
        Check(main.source[0] == (i >= 60 ? 16 : 10) && main.target[i >= 60] == 1024 &&
            main.delta[0] == main.target[0] - main.source[0], "aim and muzzle track in both axes");
    }
    Check(resources == modelQueries && muzzleUpdates == 120 && traced == 120 && pushes == pops &&
        !ammoEnchantVisible, "one particle pair per frame with glint off and no resource loads");
    AmmoEnchantInput(false);
    frame();
    Check(beams[0].die == seconds && muzzleStops && starts == 1, "local release immediately retires lease");
    Ray({1});
    ray::Volley late{1, 9};
    late.refresh = true;
    Ray(late);
    AmmoEnchantInput(true);
    frame();
    Check(starts == 1 && !death_ray::active && death_ray::rejectedRefresh, "late spread cannot resurrect ray");

    style.id = w::DeathRayId;
    style.style = {0x1020FE, 0xABCDEF, 1.f, 2};
    Send(style);
    Check(cache.styles[26] == style.style && cache.styles[25] == w::DefaultStyle(25),
        "independent death ray material loaded");
    yaw = 0;
    ray::Volley spread{1, 16, 14417};
    for (int i = 0; i < 16; ++i)
        spread.pellets[i] = {ray::Offset((i - 8) * .01f), ray::Offset((i - 5) * .01f), ray::Depth(128)};
    const unsigned shots = traced, flashes = muzzleUpdates;
    Ray(spread);
    frame();
    const auto& tracked = death_ray::actors[1];
    Check(tracked.used == 48 && starts == 49 && traced == shots + 48 &&
        muzzleUpdates == flashes + 1, "16 physical pellets, 32 branches, one muzzle");
    const auto& first = *tracked.beams[0].effect;
    const auto& last = *tracked.beams[15].effect;
    const auto& left = *tracked.beams[16].effect;
    const auto& right = *tracked.beams[17].effect;
    const auto* retained = tracked.beams[5].effect;
    const auto* trimmed = tracked.beams[6].effect;
    std::printf("volley starts=%u traces=%u particles=%u widths=%.2f/%.2f mainY=%.2f/%.2f forkY=%.2f/%.2f\n",
        starts, traced - shots, muzzleUpdates - flashes, first.width, left.width,
        first.target[1], last.target[1], left.target[1], right.target[1]);
    Check(first.width == 1.2f && left.width == .6f, "main and fork width");
    Check(first.target[1] > 0 && last.target[1] < 0, "physical pellet directions");
    Check(left.target[1] != right.target[1], "fork directions");
    frame();
    Check(starts == 49 && muzzleUpdates == flashes + 2, "pump delay keeps all pellets");
    late.count = 6;
    Ray(late);
    frame();
    Check(starts == 49 && retained->die > seconds && trimmed->die == seconds && beams[48].die == seconds,
        "smaller volley removes obsolete forks");
    // If the engine reuses a slot, a stop may not reclaim the other effect.
    beams[1].modelIndex = 6;
    beams[1].die = seconds + 3;
    Ray({1});
    Check(beams[1].die == seconds + 3 && beams[2].die == seconds, "foreign engine lease untouched");
    Ray({1, 1});
    frame();
    auto other = data;
    other.m_iId = 7;
    ReadLocalAmmoEnchant(&other);
    Check(!death_ray::active && beams[49].die == seconds, "local weapon switch");
    ReadLocalAmmoEnchant(&data);
    Ray({1, 1});
    frame();
    ReadLocalAmmoEnchant(nullptr);
    Check(!death_ray::active && beams[50].die == seconds, "death and missing data clear");
    ReadLocalAmmoEnchant(&data);
    Ray({1, 1});
    Ray({1});
    frame();
    Check(!death_ray::active && beams[51].die == seconds + .15f, "last round visible once");
    const unsigned tapped = starts;
    frame();
    Check(starts == tapped, "short tap cannot loop");
    AmmoEnchantInput(false);
    players[32].attachment[0][0] = 31;
    Ray({32, 1});
    frame();
    Check(followed == 32 && beams[52].source[0] == 31 && beams[52].target[2] == 16,
        "remote player uses own muzzle and eye height");
    other = data;
    other.iuser1 = 4;
    other.iuser2 = 32;
    ReadLocalAmmoEnchant(&other);
    frame();
    Check(starts == 53 && beams[52].source[0] == 16 && beams[52].target[2] == 0,
        "observer uses view model independently of local buttons");
    w::Packet clear{w::Kind::Peer};
    clear.player = 32;
    Send(clear);
    Check(!death_ray::active && beams[52].die == seconds, "peer leave");
    ReadLocalAmmoEnchant(&data);
    AmmoEnchantInput(true);
    Ray({1, 1});
    frame();
    const auto old = starts;
    Check(old == 54, "fresh shot before reset");
    Send(reset);
    Check(!death_ray::active && beams[old - 1].die == seconds, "protocol reset stops");
    absent = true;
    Send(self);
    Ray({1, 1});
    frame();
    frame();
    Check(starts == old, "missing smoke sprite does not use legacy asset");
    absent = false;
    AmmoEnchantVideoInit();
    Check(!death_ray::active && !death_ray::assets.beam, "video reset forgets resources");
    frame();
    Check(starts == old && death_ray::assets.beam == 10 && pushes == pops, "fresh resource lookup");
    const unsigned cold = modelQueries;
    auto impact = [](ray::ImpactFx hit) {
        auto p = ray::EncodeImpact(hit);
        Check(handler(w::Message, int(p.size), p.bytes.data()) == 1, "impact decoded");
    };
    ray::ImpactFx fan{1, false, {-2, 8, 19}, {896, 448, 224, 40, 160, 320}};
    view.vieworg[0] = 199;
    view.vieworg[1] = 4;
    view.vieworg[2] = 9.5f;
    impact(fan);
    Check(spokeWidths[0] == .08f && spokeLight[0] == .24f &&
        spokeWidths[3] == 1.35f && spokeLight[3] == 1,
        "only a spoke crossing the eye is narrowed even with a distant center");
    Check(ends == 6 && death_ray::hexHits == 1 && death_ray::spokes == 6, "six spokes");
    for (unsigned i = 0; i < 6; ++i)
    {
        const float r = fan.lengths[i] * .25f;
        Check((hex[i].flags & FBEAM_FADEOUT) && tips[i][2] == 9.5f &&
            std::fabs(tips[i][0] + 1 - r * std::cos(i * 1.04719755f)) < .001f &&
            std::fabs(tips[i][1] - 4 - r * std::sin(i * 1.04719755f)) < .001f,
            "60 degree spacing and server-clipped length");
    }
    ends = 0;
    fan.lengths[0] = 0;
    impact(fan);
    Check(ends == 5 && death_ray::spokes == 11, "occluded spoke omitted");
    fan.blast = true;
    impact(fan);
    const auto& st = green.entity.curstate;
    Check(death_ray::bursts == 1 && st.rendercolor.g == 255 && st.rendercolor.b == 84 &&
        st.rendercolor.r == 35 && st.renderamt == 220 && st.rendermode == kRenderTransAdd &&
        st.scale == .25f && green.flags == FTENT_SPRANIMATE && green.die == seconds + .375f,
        "small tinted additive explosion");
    view.vieworg[0] = 31;
    impact(fan);
    Check(st.scale == .04f, "point-blank blast remains small in the viewport");
    view.vieworg[0] = -1;
    impact(fan);
    Check(st.scale == .01f, "zero distance cannot use an engine default scale");
    view.vieworg[0] = 899;
    impact(fan);
    Check(st.scale == .40f && death_ray::bursts == 4, "distant blast has a world scale cap");
    std::fill_n(view.vieworg, 3, 0.f);
    Check(!death_ray::active && starts == old && modelQueries == cold, "impact cannot fire or load models");
    Ray({1, 1});
    frame();
    self.slots[0].id = w::LaserId;
    Send(self);
    Check(!death_ray::active && starts == old + 1 && beams[old].die == seconds, "swap to pulse retires held beam");
    Send({w::Kind::Reset, true, false});
    Send(self);
    frame();
    impact(fan);
    Check(death_ray::bursts == 4, "old session ignores late impact");
    Ray({1, 1});
    frame();
    Check(starts == old + 2 && death_ray::active == 1, "R17 type 8 still tracks slot 25");
    Ray({1});
    std::printf("ray beams=%u traces=%u particles=%u pushed=%u popped=%u\n",
        starts, traced, muzzleUpdates, pushes, pops);
}

void RaySmokeMask()
{
    using namespace ray_particles;
    constexpr int side = 128;
    constexpr GLuint white = 0x00ffffff;
    std::vector<GLuint> rgba(side * side);
    for (unsigned i = 0; i < rgba.size(); ++i) rgba[i] = white | ((i & 255u) << 24);
    GLuint original{};
    glCreateTextures(GL_TEXTURE_2D, 1, &original);
    glTextureStorage2D(original, 1, GL_RGBA8, side, side);
    glTextureSubImage2D(original, 0, 0, 0, side, side, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    EngineSpriteFrame frame{side, side, 0, 0, 0, 0, int(original)};
    EngineSprite sprite{};
    sprite.frames = 12;
    sprite.frame[0].frame = &frame;
    model_t model{};
    model.type = mod_sprite;
    model.cache.data = &sprite;
    GLuint transfer{};
    glGenBuffers(1, &transfer);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, transfer);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, transfer);
    glPixelStorei(GL_PACK_ROW_LENGTH, 207);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 157);
    glBindTextureUnit(0, original);
    glActiveTexture(GL_TEXTURE1);
    smokeMask.Prepare(&model);
    const auto masked = smokeMask.texture;
    Check(masked && masked != original && glIsTexture(masked), "impact receives an independent mask");
    GLint state{};
    glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING, &state);
    Check(GLuint(state) == transfer, "smoke restores pack PBO");
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &state);
    Check(GLuint(state) == transfer, "smoke restores unpack PBO");
    glGetIntegerv(GL_PACK_ROW_LENGTH, &state);
    Check(state == 207, "smoke restores pack rows");
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &state);
    Check(state == 157, "smoke restores unpack rows");
    glPixelStorei(GL_PACK_ROW_LENGTH, 0);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
    glDeleteBuffers(1, &transfer);
    std::vector<GLuint> result(rgba.size());
    glGetTextureImage(masked, 0, GL_RGBA, GL_UNSIGNED_BYTE, GLsizei(result.size() * 4), result.data());
    for (unsigned i = 0; i < result.size(); ++i)
        Check(result[i] == (i % 256 < 64 ? 0 : rgba[i]), "alpha threshold rejects white transparent RGB");
    glGetTextureImage(original, 0, GL_RGBA, GL_UNSIGNED_BYTE, GLsizei(result.size() * 4), result.data());
    Check(result == rgba, "other users keep all original sprite channels");
    auto bound = [] {
        GLint texture{};
        glGetIntegeri_v(GL_TEXTURE_BINDING_2D, 0, &texture);
        return GLuint(texture);
    };
    smokeMask.Prepare(&model);
    Check(smokeMask.texture == masked && bound() == original, "same-map reset reuses smoke upload");
    {
        SmokeBinding scope;
        scope.Bind(models + 11);
        Check(bound() == original && !smokeMask.draws, "wrong owner never changes the binding");
        scope.Bind(&model);
        Check(bound() == masked && smokeMask.draws == 1, "only the impact quad sees masked RGB");
    }
    glGetIntegerv(GL_ACTIVE_TEXTURE, &state);
    Check(bound() == original && state == GL_TEXTURE1, "impact restores engine binding and active unit");
    AmmoEnchantVideoInit();
    Check(!smokeMask.texture && !glIsTexture(masked) && glIsTexture(original),
        "video reset deletes only the private smoke texture");
    glActiveTexture(GL_TEXTURE0);
    glDeleteTextures(1, &original);
    Check(glGetError() == GL_NO_ERROR, "smoke mask GL state clean");
}

void Run(GLFWwindow* first, GLFWwindow* second)
{
    Setup();
    InitializeAmmoEnchant();
    RaySmokeMask();
    Check(handler && renderer && renderer->MapGeneration() == 0, "actual DLL factory and callback ABI");
    Check(!handler(w::Message, 0, nullptr), "malformed ignored");
    clientdata_t state{};
    state.m_iId = 28;
    state.viewmodel = 2;
    state.health = 800;
    ReadLocalAmmoEnchant(&state);
    AmmoEnchantFrame();
    Check(!ammoEnchantVisible && !texture && !modelReads, "feature off");
    Send({w::Kind::Reset, true, true});
    w::Packet self{w::Kind::Self};
    self.player = self.active = 1;
    self.viewmodel = 2;
    self.weaponmodel = 3;
    self.slots[0] = {8, 4, 1};
    self.slots[1] = {2, 4, 2};
    Send(self);
    w::Packet hud{w::Kind::Hud};
    hud.player = 1;
    hud.hud = {0, 70, 0, 28, .80f, .71f};
    Send(hud);
    Check(enchantPrediction.FreeReload(28) && enchantPrediction.shot == .80f, "owner prediction");
    auto peer = self;
    peer.kind = w::Kind::Peer;
    peer.player = 32;
    peer.slots[0] = {21, 4, 1};
    Send(peer);
    GLuint pbo{};
    glGenBuffers(1, &pbo);
    glBindBuffer(GL_PIXEL_UNPACK_BUFFER, pbo);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 8);
    glPixelStorei(GL_UNPACK_ROW_LENGTH, 503);
    AmmoEnchantFrame();
    GLint observed{};
    glGetIntegerv(GL_PIXEL_UNPACK_BUFFER_BINDING, &observed);
    Check(observed == int(pbo), "PBO restored");
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &observed);
    Check(observed == 8, "alignment restored");
    glGetIntegerv(GL_UNPACK_ROW_LENGTH, &observed);
    Check(observed == 503, "row length restored");
    glDeleteBuffers(1, &pbo);
    Check(texture && glIsTexture(texture) && ammoEnchantVisible, "ready");
    w::Packet ray{w::Kind::Laser};
    ray.player = 1;
    ray.width = 80;
    ray.beam = {16, 20, 64, 900, 40, 64};
    localView.attachment[0][0] = 32;
    for (int i = 0; i < 60; ++i) Send(ray);
    Check(laserReads == 1 && laserDraws == 60 && lastStart == 32 && lastWidth == 20,
          "one cached muzzle beam for every shot");
    ray.split = true;
    ray.width = 40;
    Send(ray);
    Check(laserDraws == 61 && lastStart == 8 && lastWidth == 10, "split uses server origin");
    localView.attachment[0][0] = 0;
    glGetTextureLevelParameteriv(texture, 8, GL_TEXTURE_WIDTH, &observed);
    Check(observed == 1, "complete mip chain");
    const auto firstName = texture;
    Previews(state, self, peer, hud);
    auto* avatar = players + 32;
    MetaRendererStudioEnchant result{};
    Check(Query(&localView, &models[2], 0, "gun.bmp", result) && result.texture == texture, "native view");
    Check(!Query(&localView, &models[2], 0, "view_skin.bmp", result), "arm filtered");
    Check(!Query(&localView, &models[2], 0, "reticle.bmp", result), "FX filtered");
    Check(!Query(avatar, avatar->model, 0, "body.bmp", result), "body excluded");
    Check(Query(avatar, &models[3], 0, "weapon.bmp", result), "held weapon in slot 32");
    {
        AmmoEnchantViewScope viewScope(&localView);
        localView.model = &models[7];
        Check(Query(&localView, localView.model, 0, "gun.bmp", result), "custom hand substitution");
    }
    Check(!Query(&localView, localView.model, 0, "gun.bmp", result), "unrelated replacement rejected");
    localView.model = &models[2];
    avatar->curstate.effects = EF_NODRAW;
    Check(!Query(avatar, &models[3], 0, "weapon.bmp", result), "hidden player");
    avatar->curstate.effects = 0;
    auto copy = *avatar;
    Check(!Query(&copy, &models[3], 0, "weapon.bmp", result), "copy rejected");
    peer.weaponmodel = 65535;
    Send(peer);
    AmmoEnchantFrame();
    Check(!Query(avatar, &models[3], 0, "weapon.bmp", result), "wire cannot override weapon model");
    peer.weaponmodel = 3;
    Send(peer);
    self.active = 2;
    self.viewmodel = 4;
    self.weaponmodel = 5;
    Send(self);
    Check(!AmmoEnchantHud().active && !enchantPrediction.weapon, "suppress old pose");
    state.viewmodel = 4;
    state.m_iId = 26;
    localView.model = &models[4];
    ReadLocalAmmoEnchant(&state);
    AmmoEnchantFrame();
    Check(AmmoEnchantHud().slot.id == 2 && !enchantPrediction.pact &&
        Query(&localView, &models[4], 0, "gun.bmp", result), "secondary live");
    state.health = 0;
    state.deadflag = 2;
    ReadLocalAmmoEnchant(&state);
    AmmoEnchantFrame();
    Check(!AmmoEnchantHud().active && !AmmoEnchantForModel(&localView, &models[4]), "dead view hidden");
    state.health = 500;
    state.deadflag = 0;
    state.iuser1 = 4;
    state.iuser2 = 32;
    state.viewmodel = 2;
    state.m_iId = 28;
    localView.model = &models[2];
    ReadLocalAmmoEnchant(&state);
    AmmoEnchantFrame();
    Check(AmmoEnchantHud().observing && AmmoEnchantHud().slot.id == 21 &&
        !enchantPrediction.weapon && AmmoEnchantForModel(&localView, &models[2]), "OBS_IN_EYE");
    peer.kind = w::Kind::Self;
    Send(peer);
    hud.player = 32;
    hud.hud = {9, 0, 0, 28, .6f, 1};
    Send(hud);
    Check(AmmoEnchantHud().hud.stacks == 9 && !enchantPrediction.weapon, "watched HUD isolated");
    const auto lookups = modelReads;
    for (int i = 0; i < 100; ++i) AmmoEnchantFrame();
    std::printf("steady 100 frames model lookups=%u\n", modelReads - lookups);
    Check(modelReads == lookups, "steady pose reuses model lookups");
    peer = {w::Kind::Peer};
    peer.player = 32;
    Send(peer);
    Check(!AmmoEnchantHud().active && !AmmoEnchantForModel(avatar, &models[3]), "peer disconnected");
    state.iuser1 = state.iuser2 = 0;
    self.active = 1;
    self.viewmodel = 2;
    self.weaponmodel = 3;
    Send(self);
    ReadLocalAmmoEnchant(&state);
    AmmoEnchantFrame();
    Check(AmmoEnchantForModel(&localView, &models[2]) && texture == firstName, "respawn reuses mask");
    Send(Demo(23, 3));
    PreviewFrame();
    Check(AmmoEnchantHud().previewId == 23, "pending preview before video reset");
    AmmoEnchantVideoInit();
    Check(!audition.id && !previewDraw.effect.texture && !AmmoEnchantHud().previewId, "video clears preview");
    Check(!glIsTexture(firstName) && !ammoEnchantVisible && AmmoEnchantHud().active == 1, "video init");
    AmmoEnchantFrame();
    Check(texture && glIsTexture(texture) && counts.preparations == 2, "video mask rebuilt");
    AmmoEnchantVideoInit();
    glfwMakeContextCurrent(second);
    AmmoEnchantFrame();
    Check(texture && glIsTexture(texture) && counts.preparations == 3, "second GL context");
    Send({w::Kind::Reset, true, false});
    Send(self);
    AmmoEnchantFrame();
    Check(!ammoEnchantVisible && AmmoEnchantHud().active == 1, "glint disabled independently");
    w::Packet cleanse{w::Kind::Tip};
    cleanse.tip = w::Cleanse;
    Send(cleanse);
    Check(cleaned == 1, "cleanse event");
    DeathRay(state, self);
    Send({w::Kind::Reset, false, false});
    Check(!AmmoEnchantHud().active && !ammoEnchantVisible && !enchantPrediction.weapon, "disable reset");
    ResetAmmoEnchant();
    Check(!cache.owner && !cache.armed && !cache.enabled, "map reset");
    const auto retired = texture;
    ShutdownAmmoEnchant();
    Check(!renderer && !texture && !glIsTexture(retired) && glGetError() == GL_NO_ERROR, "context cleanup");
    glfwMakeContextCurrent(first);
    Check(glGetError() == GL_NO_ERROR, "first context clean");
}
}

CreateInterfaceFn Sys_GetFactory(HINTERFACEMODULE module)
{
    return reinterpret_cast<CreateInterfaceFn>(GetProcAddress(reinterpret_cast<HMODULE>(module), "CreateInterface"));
}

namespace csol::client
{
metahook_api_t* api{};
cl_enginefunc_t engine{};
engine_studio_api_t studio{};
ref_params_t view{};
void UpdateDeathRayParticles(unsigned actor, float, const model_t* muzzle, const model_t* impact,
    const std::array<float,3>&, const std::array<float,3>&) noexcept
{
    Check(actor == unsigned(followed) && muzzle == models + 11 && impact == models + 12, "particle models and owner");
    ++muzzleUpdates;
}
void StopDeathRayMuzzle(unsigned, float) noexcept { ++muzzleStops; }
bool EnsureGraphics() { return true; }
void SynchronizeSession() {}
void ClearSirenShockImpact() { ++cleaned; }
int CameraIsThirdPerson() { return 0; }
void ResetLaserBeams() {}
void QueueLaserBeam(model_t* sprite, const std::array<float,3>& start,
    const std::array<float,3>& end, float width, bool local)
{
    Check(sprite == &models[9] && local && end[0] == 450, "correct sprite, endpoint and viewer");
    ++laserDraws;
    lastStart = start[0];
    lastWidth = width;
}
}

int main(int argc, char** argv)
{
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOOPENFILEERRORBOX);
    if (argc != 4) return 2;
    HMODULE dlls[3]{};
    for (int i = 0; i < 3; ++i)
    {
        dlls[i] = LoadLibraryExA(argv[i + 1], nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
        Check(dlls[i] != nullptr, "fixture DLL load");
    }
    plugin = reinterpret_cast<HINTERFACEMODULE>(dlls[2]);
    Check(glfwInit() != 0, "GLFW init");
    glfwWindowHint(GLFW_VISIBLE, GLFW_FALSE);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 4);
    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 5);
    auto* first = glfwCreateWindow(64, 64, "first", nullptr, nullptr);
    auto* second = glfwCreateWindow(64, 64, "second", nullptr, nullptr);
    Check(first && second, "two independent GL contexts");
    glfwMakeContextCurrent(first);
    glewExperimental = GL_TRUE;
    Check(glewInit() == GLEW_OK, "GLEW init");
    while (glGetError() != GL_NO_ERROR) {}
    Run(first, second);
    glfwDestroyWindow(second);
    glfwDestroyWindow(first);
    glfwTerminate();
    for (int i = 2; i >= 0; --i) FreeLibrary(dlls[i]);
    std::printf("PASS %u client registration, pose and GL lifecycle checks\n", assertions);
}
