// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstddef>
#include <vector>
#include "goldcraft/resource_stamp.hpp"
#include "csol_loader.h"

// A read is eligible only when both observations of the original open file
// agree. A later query must also resolve the same VFS winner and pack range.
struct GoldCraftStudioSource
{
    goldcraft::filesystem::ResourceStamp identity{};
    bool stable{};
    void Read(FileHandle_t file, void* buffer, int length);
};

unsigned char* COM_LoadModelFile(const char* name, int* length, GoldCraftStudioSource& source);
void GoldCraftResetStudioRegistrations();
bool GoldCraftTryStudioRegistration(const char* path, const char* advertised, const cvar_t& sounds);

// Both resident headers and evicted models feed these same native consumers.
namespace goldcraft::studio
{
inline void ExternalTexture(const char* name)
{
    const auto length = Q_strlen(name);
    if (length < 4 || length > MAX_QPATH - 2) return;
    char texture[MAX_QPATH];
    Q_strcpy(texture, name);
    auto* extension = texture + length - 4;
    Q_strcpy(extension, "T.mdl");
#ifndef _WIN32
    if (!FS_FileExists(texture)) extension[0] = 't';
#endif
    PF_precache_generic_I(texture);
}

inline void SequenceGroup(const char* name)
{
    if (!name[0]) return;
    char group[MAX_QPATH];
    Q_strcpy(group, name);
    ForwardSlashes(group);
    PF_precache_generic_I(group);
}

inline void Sound(const char* model, const char* sample)
{
    if (!sample[0]) return;
    const auto resource = GoldCraftStudioSoundResource(model, 5004, sample);
    if (resource.kind == guest::cof::StudioSoundKind::OriginalMissing) return;
    PF_precache_generic_I(resource.kind == guest::cof::StudioSoundKind::LocalResource ?
        resource.resource.data() : va("sound/%s", sample));
}
}

// A transient, complete decoded file for the dedicated resource-advertisement
// pass. It never masquerades as a published Studio cache or survives the pass.
class GoldCraftStudioResourceFile
{
public:
    GoldCraftStudioResourceFile()=default;
    ~GoldCraftStudioResourceFile();
    GoldCraftStudioResourceFile(const GoldCraftStudioResourceFile&)=delete;
    GoldCraftStudioResourceFile& operator=(const GoldCraftStudioResourceFile&)=delete;
    bool Load(model_t* model);
    studiohdr_t* Header() const{return header_;}
private:
    unsigned char* file_{};
    std::vector<std::byte> expanded_;
    studiohdr_t* header_{};
};
