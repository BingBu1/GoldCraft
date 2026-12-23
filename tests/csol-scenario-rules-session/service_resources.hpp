// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "sdk_engine.hpp"
#include "../../native/csol/server/custom/gameplay_settings.h"
#include "../../native/csol/server/scenario/core/scenario_runtime.h"
#include "../csol-scenario-difficulty/support.hpp"
#include <cstddef>
#include <filesystem>
#include <limits>
#include <string_view>

// The controlled engine has no filesystem or Studio loader. Supply a
// read-only resource root for sizes and the service tables actually parsed
// here. Preserve the authored map, difficulty, NAV and negative cases.
namespace sdk_test
{
// Music and kick registration require the exact access token bound to
// the active scenario GameRules. A detached session has no owner.
inline std::shared_ptr<CCSOLScenarioRuntime> InstallServiceRuntime()
{
    Require(!g_pGameRules, "service fixture has retired the prior GameRules");
    g_pGameRules = InstallGameRules();
    Require(g_pGameRules && !CSOL_RulesRejected(), "service fixture installs actual GameRules");
    CSOLScenarioSdkScope scope;
    auto runtime = CSOL_ScenarioRuntimeForAccess(scope.EntityAccess().get());
    Require(scope.Scenario() && scope.Current() && runtime && runtime->session &&
        runtime->RuleProfile() == csol::scenario::RulesProfile::StandardVer2,
        "active scenario rules own the standard service runtime");
    return runtime;
}

// The legacy ticket queue and immediate local coins are separate policies.
// This temporary CVAR belongs to the in-process test engine only.
inline void TestQueuedRewards(Engine& engine)
{
    engine.Set("csol_custom_loot_coins", "0");
    Require(!CSOL_CustomFeatureEnabled(csol::scenario::custom::Feature::LootCoins),
        "legacy reward cases run with the local coin policy disabled");
}

namespace fs = std::filesystem;
class ServiceResources
{
    inline static ServiceResources* current{};
    const fs::path root;
    std::map<std::string, std::string> tables, skills;
    std::map<std::string, int, std::less<>> lengths;
    decltype(g_engfuncs.pfnGetFileSize) oldSize = g_engfuncs.pfnGetFileSize;
    decltype(g_engfuncs.pfnGetModelPtr) oldModel = g_engfuncs.pfnGetModelPtr;

    struct Geometry
    {
        studiohdr_t header{};
        mstudiobbox_t body{};
    } initial;

    fs::path Resolve(const fs::path& relative) const
    {
        if (relative.empty() || relative.has_root_path()) return {};
        auto path = root;
        for (const auto& component : relative)
        {
            if (component == "." || component == ".." || component.native().find(L':') != fs::path::string_type::npos)
                return {};
            path /= component;
            const auto flags = GetFileAttributesW(path.c_str());
            if (flags == INVALID_FILE_ATTRIBUTES || (flags & FILE_ATTRIBUTE_REPARSE_POINT)) return {};
        }
        return fs::is_regular_file(path) ? path : fs::path{};
    }

    static int Size(const char* name)
    {
        const auto& files = sdk_test::Engine::self->files;
        if (const auto found = files.find(name); found != files.end())
            return static_cast<int>(found->second.size());
        auto& sizes = current->lengths;
        if (const auto found = sizes.find(name); found != sizes.end()) return found->second;
        const auto path = current->Resolve(name);
        if (path.empty()) return -1;
        const auto size = fs::file_size(path);
        if (size > (std::numeric_limits<int>::max)()) return -1;
        return sizes.emplace(name, static_cast<int>(size)).first->second;
    }

    static void* InitialModel(edict_t* entity)
    {
        constexpr auto name = "models/player/zombi_origin/zombi_origin.mdl";
        const auto& models = sdk_test::Engine::self->models;
        const auto found = models.find(name);
        if (!entity || !entity->v.model || std::strcmp(STRING(entity->v.model), name) ||
            found == models.end() || entity->v.modelindex != found->second)
            throw std::runtime_error("unexpected initial monster model query");
        return &current->initial.header;
    }

public:
    explicit ServiceResources(const char* directory) : root(fs::canonical(directory))
    {
        sdk_test::Require(!current && fs::is_directory(root), "one frozen SDK resource directory");
        for (const auto* name : {"maps/ZBS.json", "maps/ZBS_Champ_ZT_Default.cso", "maps/ZBS_message.cso"})
        {
            const auto file = Resolve(name);
            if (file.empty() || !fs::file_size(file))
                throw std::runtime_error(std::string("missing service resource: ") + name);
            tables.emplace(name, difficulty_test::Read(file));
        }
        // As in the pool fixture, expose one non-shield box only for the
        // initial monster. This suite does not decode or animate an MDL.
        initial.header.length = static_cast<int>(sizeof initial);
        initial.header.numhitboxes = 1;
        initial.header.hitboxindex = static_cast<int>(offsetof(Geometry, body));
        initial.body.group = HITGROUP_CHEST;
        current = this;
        g_engfuncs.pfnGetFileSize = Size;
        g_engfuncs.pfnGetModelPtr = InitialModel;
    }
    ServiceResources(const ServiceResources&) = delete;
    ServiceResources& operator=(const ServiceResources&) = delete;
    ~ServiceResources()
    {
        g_engfuncs.pfnGetModelPtr = oldModel;
        g_engfuncs.pfnGetFileSize = oldSize;
        current = nullptr;
    }
    static void InsertSkills(std::map<std::string, std::string>& files)
    {
        auto& skills = current->skills;
        if (skills.empty())
        {
            for (const auto* name : {"resource/ModeEvent/modeevent.csv", "sound/sentences.json",
                "classes2/emotion.csv", "resource/csol/cso_titles.txt"})
            {
                const auto file = current->Resolve(name);
                if (file.empty() && std::string_view(name) == "resource/csol/cso_titles.txt") continue;
                if (file.empty() || !fs::file_size(file))
                    throw std::runtime_error(std::string("missing character service resource: ") + name);
                skills.emplace(name, difficulty_test::Read(file));
            }
        }
        files.insert(skills.begin(), skills.end());
    }
    static void Insert(std::map<std::string, std::string>& files)
    {
        files.insert(current->tables.begin(), current->tables.end());
    }
};
}
