// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/scenario/core/siren_shock.hpp"
#include "../../native/csol/client/scenario/core/siren_wave.hpp"
#include "../../native/csol/client/runtime.hpp"
#include "../../native/csol/scenario/custom/siren_shock.hpp"
#include "../../native/csol/scenario/custom/siren_wave.hpp"
#include <event_api.h>
#include <triangleapi.h>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace csol::client
{
metahook_api_t* api{};
cl_enginefunc_t engine{};
ref_params_t view{};
void SynchronizeSession() {}
int ScenarioHudLevel() { return -1; }
}

namespace
{
namespace shock = csol::siren_shock;
namespace wave = csol::siren_wave;
cmd_function_t reconnect{};
cl_entity_t player{};
std::unordered_map<std::string,pfnUserMsgHook> messages;
int nativeCalls{}, plays{}, stops{};
float clockTime = 60.25f;

void Check(bool value, const char* message)
{
    if (!value) { std::fprintf(stderr,"%s\n",message); std::exit(1); }
}

int StockMessage(const char*, int, void*) { return 19; }

void StockReconnect()
{
    ++nativeCalls;
    Check(stops == plays, "old emitter still ringing at native reconnect");
    std::ostringstream out;
    csol::client::SirenWaveDiagnostics(out);
    const auto line = out.str();
    Check(line.find("\"ringing\":0") != std::string::npos &&
          line.find("\"release\":0") != std::string::npos &&
          line.find("\"fovPull\":0") != std::string::npos &&
          line.find("\"sirenWave\":{\"casts\":0") != std::string::npos,
          "old map presentation still present at native reconnect");
}

void CheckOverlappingWaves()
{
    using namespace csol::client;
    static model_t sprite{};
    static unsigned vertices;
    std::strcpy(sprite.name, wave::Sprite);
    sprite.type = mod_sprite;
    sprite.numframes = 1;
    engine.pEventAPI->EV_FindModelIndex = [](const char* name) { return std::strcmp(name, wave::Sprite) ? 0 : 1; };
    engine.hudGetModelByIndex = [](int index) { return index == 1 ? &sprite : nullptr; };
    triangleapi_t tri{};
    tri.SpriteTexture = [](model_t* image, int) { return int(image == &sprite); };
    tri.RenderMode = tri.Begin = [](int) {};
    tri.CullFace = [](TRICULLSTYLE) {};
    tri.End = [] {};
    tri.Color4f = [](float, float, float, float) {};
    tri.TexCoord2f = [](float, float) {};
    tri.Vertex3fv = [](float*) { ++vertices; };
    engine.pTriAPI = &tri;

    std::array<unsigned char, wave::WeaponBytes> packet{};
    std::fill(packet.begin() + 40, packet.begin() + wave::MessageBytes, 255);
    const auto send = [&](int size) { messages.at(wave::Message)(wave::Message, size, packet.data()); };
    const auto sample = [&](float time, int rings) {
        clockTime = time;
        vertices = 0;
        DrawSirenWave();
        Check(vertices == rings * wave::Horns * wave::Samples * 4, "unexpected simultaneous ring count");
    };
    clockTime = 50;
    send(wave::MessageBytes);
    sample(50.1f, 1);
    const float pitch = -25.f;
    std::memcpy(packet.data() + wave::MessageBytes, &pitch, sizeof pitch);
    send(wave::WeaponBytes);
    send(wave::WeaponBytes - 1);
    const float invalid = 120.f;
    std::memcpy(packet.data() + wave::MessageBytes, &invalid, sizeof invalid);
    send(wave::WeaponBytes);
    sample(50.2f, 3);
    sample(50.3f, 4);
    sample(50.9f, 1);
    sample(51, 0);
    ResetSirenWave();
    engine.pTriAPI = nullptr;
    clockTime = 60.25f;
}

void Hit(unsigned generation, unsigned seed = 7, float release = 60.f)
{
    std::array<unsigned char,wave::MessageBytes> cast{};
    auto hit = shock::Encode({generation,1,seed,release,4.f,.75f,{20,0,100},true,81});
    Check(messages.at(wave::Message)(wave::Message, sizeof cast, cast.data()) == 19 &&
          messages.at(shock::Message)(shock::Message, sizeof hit, hit.data()) == 19,
          "message chain did not reach downstream handler");
    client_data_t data{};
    data.fov = 90.f;
    csol::client::SirenShockFov(data);
    Check(data.fov < 90.f && plays == stops+1, "control hit is inactive");
}
}

int main()
{
    using namespace csol::client;
    metahook_api_t meta{};
    api = &meta;
    reconnect.function = StockReconnect;
    meta.FindCmd = [](const char* name) -> cmd_function_t*
    { return !std::strcmp(name,"reconnect") ? &reconnect : nullptr; };
    meta.HookCmd = [](const char* name, xcommand_t callback) -> xcommand_t
    {
        Check(!std::strcmp(name,"reconnect"),"unexpected command hook");
        const auto prior = reconnect.function;
        reconnect.function = callback;
        return prior;
    };
    meta.HookUserMsg = [](const char* name, pfnUserMsgHook callback) -> pfnUserMsgHook
    {
        const auto it = messages.find(name);
        const auto prior = it == messages.end() ? StockMessage : it->second;
        messages[name] = callback;
        return prior;
    };
    view.health = 100;
    player.index = 1;
    engine.GetLocalPlayer = [] { return &player; };
    engine.GetClientTime = [] { return clockTime; };
    event_api_t events{};
    engine.pEventAPI = &events;
    events.EV_PlaySound = [](int entity, float*, int channel, const char* sample, float, float, int, int)
    {
        Check(entity == 81 && channel == CHAN_ITEM && !std::strcmp(sample,shock::Ring),"unexpected sound");
        ++plays;
    };
    events.EV_StopSound = [](int entity, int channel, const char* sample)
    {
        Check(entity == 81 && channel == CHAN_ITEM && !std::strcmp(sample,shock::Ring),"wrong sound stopped");
        ++stops;
    };

    InitializeSirenWave();
    InitializeSirenWave();
    CheckOverlappingWaves();
    reconnect.function();
    Check(nativeCalls == 1 && stops == 0,"ordinary reconnect changed");
    Hit(1);
    reconnect.function();
    reconnect.function();
    Check(nativeCalls == 3 && stops == 1,"repeated reconnect stopped the sound twice");
    messages.at("InitHUD")("InitHUD",0,nullptr);
    Hit(2);
    reconnect.function();
    Check(nativeCalls == 4 && plays == 2 && stops == 2,"new map hit was lost");
    messages.at("InitHUD")("InitHUD",0,nullptr);
    Hit(3);
    ClearSirenShockImpact();
    ClearSirenShockImpact();
    client_data_t data{};
    data.fov = 90.f;
    SirenShockFov(data);
    Check(data.fov == 90.f && plays == 3 && stops == 3, "cleanse must stop ringing and FOV exactly once");
    auto stale = shock::Encode({3,1,6,60.f,4.f,.75f,{20,0,100},true,81});
    Check(messages.at(shock::Message)(shock::Message, sizeof stale, stale.data()) == 19 &&
          plays == 3 && stops == 3, "late packet crossed the cleanse boundary");
    clockTime = 60.75f;
    Hit(3,8,60.5f);
    reconnect.function();
    Check(nativeCalls == 5 && plays == 4 && stops == 4, "fresh same-life impact lost after cleanse");
    std::puts("Siren impact, cleanse, stale rejection, same-life re-hit and reconnect passed.");
}
