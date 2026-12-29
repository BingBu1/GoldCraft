// SPDX-License-Identifier: GPL-3.0-or-later
#include "siren_shock.hpp"
#include "scenario_upgrades.hpp"
#include "../../runtime.hpp"
#include "../../resource_refresh.hpp"
#include "../../user_message_chain.hpp"
#include "../../../scenario/custom/siren_shock.hpp"
#include <VGUI/ISurface.h>
#include <event_api.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <ostream>
#include <utility>

namespace csol::client
{
namespace
{
namespace shock = csol::siren_shock;
constexpr int Width = 256, Height = 128, Frames = 8;
vgui::ISurface* surface{};
std::array<int,Frames> textures{};
bool prepared{}, ready{}, active{}, ringing{}, retired{};
shock::Hit hit{};
float boundary{-1}, age{}, amount{}, roll{}, fovPull{};
unsigned received{}, rejected{}, paints{}, sounds{}, stops{};
pfnUserMsgHook previous{}, previousReset{}, previousDeath{}, previousSpectator{};

void Stop()
{
    const bool stop = std::exchange(ringing, false);
    active = false;
    age = amount = roll = fovPull = 0;
    if (stop && engine.pEventAPI && engine.pEventAPI->EV_StopSound)
    {
        engine.pEventAPI->EV_StopSound(hit.emitter, CHAN_ITEM, shock::Ring);
        ++stops;
    }
}

void RetireLife()
{
    retired = true;
    boundary = engine.GetClientTime();
    Stop();
}

bool Alive(const ref_params_s& params)
{
    const auto* local = engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    return params.health > 0 && !params.spectator && !params.intermission &&
        local && !local->curstate.iuser1 && !local->curstate.spectator;
}

bool Sample(float now)
{
    if (!active) return false;
    const float elapsed = now - hit.release;
    if (!std::isfinite(elapsed) || elapsed < -1.f || elapsed >= hit.duration)
    {
        Stop();
        return false;
    }
    // Packet time and interpolated view time can straddle one another.
    age = std::max(age, elapsed);
    const float attack = std::clamp(age * 7.f, 0.f, 1.f);
    const float tail = std::clamp((hit.duration-age) / (hit.duration*.65f), 0.f, 1.f);
    amount = hit.strength * attack * tail * tail * (3.f-2.f*tail);
    return true;
}

int Receive(const char* name, int size, void* data)
{
    if (data && size == sizeof(shock::Wire))
    {
        SynchronizeSession();
        shock::Wire wire;
        std::memcpy(wire.data(), data, sizeof wire);
        const auto next = shock::Decode(wire);
        const float now = engine.GetClientTime();
        if (next && Alive(view) && std::isfinite(now) &&
            next->release >= boundary && next->release <= now+1.f && now < next->release+next->duration &&
            (!hit.seed || next->generation > hit.generation ||
             (next->generation == hit.generation && (next->life > hit.life ||
              (next->life == hit.life && !retired && next->seed != hit.seed && next->release >= hit.release)))))
        {
            Stop();
            hit = *next;
            active = true;
            retired = false;
            ++received;
            const auto* ev = engine.pEventAPI;
            if (hit.sound && ev && ev->EV_PlaySound && ev->EV_StopSound)
            {
                // Use the monster's unused item channel, independent of its model voice/body cues.
                ringing = true;
                ++sounds;
                ev->EV_PlaySound(hit.emitter, hit.source.data(), CHAN_ITEM, shock::Ring,
                                 .72f * hit.strength, .28f, 0, 100);
            }
        }
        else ++rejected;
    }
    else ++rejected;
    return previous ? previous(name, size, data) : 1;
}

int ResetHud(const char* name, int size, void* data)
{
    // Also used by same-life HUD replays. Drop the presentation at this reliable
    // boundary without retiring an otherwise valid life.
    ClearSirenShockImpact();
    return previousReset ? previousReset(name, size, data) : 1;
}

int Death(const char* name, int size, void* data)
{
    const auto* local = engine.GetLocalPlayer();
    if (local && data && size >= 4 && static_cast<const unsigned char*>(data)[1] == local->index)
        RetireLife();
    return previousDeath ? previousDeath(name, size, data) : 1;
}

int Spectator(const char* name, int size, void* data)
{
    if (data && size == 2)
    {
        const auto* flags = static_cast<const unsigned char*>(data);
        const auto* local = engine.GetLocalPlayer();
        if (local && flags[0] == local->index && flags[1]) RetireLife();
    }
    return previousSpectator ? previousSpectator(name,size,data) : 1;
}

void MakeFrame(std::array<unsigned char, Width*Height*4>& pixels, int frame)
{
    std::uint32_t noise = 0x9e3779b9u * unsigned(frame + 1);
    for (int y = 0; y < Height; ++y)
    {
        const float dy = (2.f*y+1)/Height-1.f;
        const int band = (y + 17*frame) % 61;
        for (int x = 0; x < Width; ++x)
        {
            const float dx = (2.f*x+1)/Width-1.f;
            const float radius = dx*dx + dy*dy;
            const float edge = std::clamp((radius-.15f)*1.65f, 0.f, 1.f);
            const float mask = edge*edge*(3.f-2.f*edge);
            noise ^= noise << 13;
            noise ^= noise >> 17;
            noise ^= noise << 5;
            const int grain = int(noise & 63);
            const int level = (grain>51 ? (grain-51)*5 : grain/5) + (band<2 ? 22 : 0);
            const auto i = (y*Width+x)*4;
            pixels[i] = static_cast<unsigned char>(16 + level);
            pixels[i+1] = static_cast<unsigned char>(4 + level*3/4);
            pixels[i+2] = static_cast<unsigned char>(8 + level*4/5);
            pixels[i+3] = static_cast<unsigned char>(mask*(211 + grain/2));
            // A low-contrast twin-horn outline briefly emerges in peripheral static.
            if (frame == 3 || frame == 4)
            {
                const float u = dx + .77f, v = dy + .09f;
                const bool pole = std::abs(u) < .011f && v > -.19f && v < .34f;
                const bool left = u < 0 && u > -.11f && std::abs(v+.16f-.2f*u) < .013f-.24f*u;
                const bool right = u >= 0 && u < .10f && std::abs(v+.09f+.18f*u) < .012f+.26f*u;
                if (pole || left || right)
                {
                    pixels[i] = 6; pixels[i+1] = 3; pixels[i+2] = 4;
                    pixels[i+3] = static_cast<unsigned char>(mask*249);
                }
            }
        }
    }
}
}

void InitializeSirenShock()
{
    InstallChainedUserMessage(shock::Message, Receive, previous);
    InstallChainedUserMessage("ResetHUD", ResetHud, previousReset);
    InstallChainedUserMessage("DeathMsg", Death, previousDeath);
    InstallChainedUserMessage("Spectator", Spectator, previousSpectator);
}

void ClearSirenShockImpact()
{
    // Preserve generation, life and last seed for replay filtering.
    boundary = engine.GetClientTime();
    Stop();
}

void ResetSirenShock()
{
    Stop();
    hit = {};
    boundary = -1;
    retired = false;
}

void ReleaseSirenShockVideo()
{
    if (surface)
        for (int& texture : textures)
            if (texture) surface->DeleteTextureByID(std::exchange(texture,0));
    prepared = ready = false;
    surface = nullptr;
    Stop();
}

void PrepareSirenShockVideo()
{
    if (prepared || ScenarioHudLevel() < 0 || !ResourceReadsAllowed()) return;
    const auto factory = api->GetEngineFactory();
    surface = factory ? static_cast<vgui::ISurface*>(factory(VGUI_SURFACE_INTERFACE_VERSION,nullptr)) : nullptr;
    if (!surface) return;
    std::array<unsigned char,Width*Height*4> pixels;
    for (int i = 0; i < Frames; ++i)
    {
        const int texture = surface->CreateNewTextureID(true);
        if (!texture) break;
        textures[i] = texture;
        MakeFrame(pixels, i);
        surface->DrawSetTextureRGBA(texture, pixels.data(), Width, Height, 1, true);
        if (!surface->IsTextureIDValid(texture)) break;
        if (i+1 == Frames) ready = true;
    }
    if (!ready) ReleaseSirenShockVideo();
    prepared = true;
}

void PaintSirenShock()
{
    if (!active || !ready || !Sample(engine.GetClientTime())) return;
    if (!Alive(view)) { RetireLife(); return; }
    const int alpha = int(std::lround(255.f*amount));
    if (!alpha) return;
    const auto panel = surface->GetEmbeddedPanel();
    int width{}, height{};
    surface->GetScreenSize(width,height);
    if (!panel || width <= 0 || height <= 0) return;
    const int frame = (unsigned(age*9.f) + hit.seed) % Frames;
    surface->PushMakeCurrent(panel,false);
    surface->DrawSetColor(255,255,255,alpha);
    surface->DrawSetTexture(textures[frame]);
    surface->DrawTexturedRect(0,0,width,height);
    surface->PopMakeCurrent(panel);
    ++paints;
}

void SirenShockView(ref_params_s& params)
{
    if (!active) return;
    if (!Alive(params)) { RetireLife(); return; }
    const auto* local = engine.GetLocalPlayer();
    if (params.nextView || params.onlyClientDraw || params.viewentity != local->index || !Sample(params.time)) return;
    const float phase = float(hit.seed & 15u)*.39f;
    const float shake = amount * std::max(0.f, 1.f - age / 1.4f);
    roll = shake * 2.4f * std::sin(age*13.f + phase);
    params.viewangles[2] += roll;
    params.viewangles[0] += shake * .65f * std::sin(age*19.f + phase);
    engine.pfnAngleVectors(params.viewangles,params.forward,params.right,params.up);
}

void SirenShockFov(client_data_s& data)
{
    if (!active || !Sample(engine.GetClientTime()) || !Alive(view) || !std::isfinite(data.fov)) return;
    // The weapon supplies a fresh absolute FOV. Zero is the default-FOV sentinel.
    fovPull = data.fov > 5 ? std::min(2.2f, data.fov*.025f) * amount * std::max(0.f, 1.f-age/1.3f) : 0.f;
    data.fov -= fovPull;
}

void SirenShockDiagnostics(std::ostream& out)
{
    out << ",\"sirenShock\":{\"received\":" << received << ",\"rejected\":" << rejected
        << ",\"active\":" << active << ",\"textures\":" << ready << ",\"paints\":" << paints
        << ",\"sounds\":" << sounds << ",\"stops\":" << stops << ",\"ringing\":" << ringing
        << ",\"release\":" << hit.release << ",\"life\":" << hit.life << ",\"amount\":" << amount
        << ",\"roll\":" << roll << ",\"fovPull\":" << fovPull << ",\"emitter\":" << hit.emitter << '}';
}
}
