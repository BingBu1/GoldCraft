// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the real message, image decoder and draw callback with a newly mounted skin.
#include "native/csol/client/scenario/core/damage_display.cpp"
#include "native/csol/client/scenario/core/damage_options.cpp"
#include "tests/vgui-resource-refresh/stubs.hpp"
#include <filesystem>
#include <fstream>
#include <iostream>

namespace {
std::filesystem::path resourceRoot;
bool mounted{};
void Quiet(const char*, ...) {}
cl_entity_t target{};
model_t targetModel{};

class CaptureSurface : public vgui::SurfaceStub {
public:
    int created{}, uploaded{}, polygons{}, bound{};
    int CreateNewTextureID(bool) override { return ++created; }
    void DrawSetTextureRGBA(int id, const unsigned char* rgba, int w, int h, int, bool) override {
        if (!rgba || w < 1 || h < 1 || id < 1) throw std::runtime_error("invalid texture upload");
        ++uploaded;
    }
    void DrawSetTexture(int id) override { bound = id; }
    void DrawTexturedPolygon(int count, vgui::Vertex_t* vertices) override {
        if (count != 4 || !vertices || bound <= 0 || bound > uploaded ||
            vertices[1].m_Position.x <= vertices[0].m_Position.x ||
            vertices[1].m_TexCoord.x <= vertices[0].m_TexCoord.x)
            throw std::runtime_error("invalid digit quad");
        ++polygons;
    }
};
}

CreateInterfaceFn Sys_GetFactory(HINTERFACEMODULE) { return nullptr; }

namespace csol::client {
cl_enginefunc_t engine{};
metahook_api_t* api{};
ref_params_t view{};
// Game menus and spray options are outside the damage panel under test.
void MountResources() {}
void CreateSprayOptions(void*) {}
void ApplySprayOptions(void*) {}
void ReleaseSprayOptions() {}
void SprayOptionsFrame() {}
void ResetSpray() {}
void SynchronizeSession() {}
bool ResourceContentExists(const char* name) {
    return mounted && std::string_view(name) != damage::StyleResource &&
           std::filesystem::is_regular_file(resourceRoot / name);
}
std::vector<std::byte> ReadResource(const char* name) {
    if (!ResourceContentExists(name)) throw std::runtime_error(name);
    std::ifstream in(resourceRoot / name, std::ios::binary | std::ios::ate);
    std::vector<std::byte> bytes(static_cast<std::size_t>(in.tellg()));
    in.seekg(0);
    if (!in.read(reinterpret_cast<char*>(bytes.data()), bytes.size())) throw std::runtime_error(name);
    return bytes;
}
}

int main(int argc, char** argv) {
    using namespace csol::client;
    if (argc != 2) return 1;
    resourceRoot = argv[1];
    CaptureSurface surface;
    g_pVGuiSurface2 = &surface;
    ready = true;
    engine.GetClientTime = []() { return 10.f; };
    engine.GetEntityByIndex = [](int id) -> cl_entity_t* { return id == 2 ? &target : nullptr; };
    engine.pfnRandomLong = [](int low, int) { return low; };
    engine.Con_DPrintf = Quiet;
    target.model = &targetModel;
    targetModel.type = mod_studio;
    std::string error;
    if (!ReloadDamageResources(error, true) || !DamageSkins().empty()) return 2;
    mounted = true;
    if (!ReloadDamageResources(error, true) || DamageSkins().size() != 46) return 3;
    std::array<unsigned char, 9> packet{206, 2, 0, 0, 0, 123, 0, 0, 0};
    cvar_t choice{};
    selected = &choice;
    for (const auto& skin : DamageSkins()) {
        choice.value = float(skin.id);
        ResetDamageDisplay();
        if (ReceiveDamage("MPToCL", int(packet.size()), packet.data()) != 1 || DamageEntries().size() != 1) return 4;
        PrepareDamageGraphics(skin.id);
        int before = surface.polygons;
        PaintNumber(DamageEntries().front(), skin.id, {}, 320, 200);
        if (surface.polygons - before != 3) return 5;
    }
    if (surface.polygons != 138) return 6;
    ResetDamageGraphics();
    std::cout << "46 downloaded skins drew 138 digit quads for damage 123 after cold mount\n";
}
