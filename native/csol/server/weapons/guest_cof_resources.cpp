// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "guest_cof_resources.hpp"
#include "../../../guest/cof/shotgun_spec.hpp"
#include "guest_cof_famas_resources.hpp"

#include <charconv>
#include <cmath>
#include <cstring>
#include <limits>
#include <span>
#include <utility>

#pragma clang fp contract(off)

namespace csol::server::cof
{
namespace
{
class Tokens
{
public:
    explicit Tokens(std::string_view input) noexcept : input_(input) {}
    bool Next(std::string_view& token) noexcept
    {
        for (;;)
        {
            while (at_ < input_.size() && static_cast<unsigned char>(input_[at_]) <= ' ') ++at_;
            if (at_ + 1 < input_.size() && input_[at_] == '/' && input_[at_ + 1] == '/')
            { while (at_ < input_.size() && input_[at_] != '\n') ++at_; }
            else break;
        }
        if (at_ == input_.size()) return false;
        const auto start = at_++;
        if (input_[start] == '{' || input_[start] == '}') token = input_.substr(start, 1);
        else if (input_[start] == '"')
        {
            const auto value = at_;
            while (at_ < input_.size() && input_[at_] != '"')
            {
                if (input_[at_] == '\0' || input_[at_] == '\n' || input_[at_] == '\r')
                { failed_ = true; return false; }
                ++at_;
            }
            if (at_ == input_.size()) { failed_ = true; return false; }
            token = input_.substr(value, at_++ - value);
        }
        else
        {
            while (at_ < input_.size() && static_cast<unsigned char>(input_[at_]) > ' ' &&
                   input_[at_] != '{' && input_[at_] != '}' && input_[at_] != '"') ++at_;
            token = input_.substr(start, at_ - start);
        }
        return true;
    }
    bool End() const noexcept { return !failed_ && at_ == input_.size(); }
private:
    std::string_view input_;
    std::size_t at_{};
    bool failed_{};
};

template<class Resources>
bool Metadata(std::string_view text, std::string_view classname, Resources& value) noexcept
{
    if (text.empty() || text.size() > 16384 || text.find('\0') != text.npos) return false;
    Tokens tokens(text);
    std::string_view key, token, data;
    unsigned found{};
    while (tokens.Next(key))
    {
        if (key.empty() || key == "{" || key == "}" || !tokens.Next(token) || token != "{" ||
            !tokens.Next(token) || token != "data" || !tokens.Next(data) || data.empty() ||
            !tokens.Next(token) || token != "}") return false;
        unsigned bit{};
        if (key == "classname") bit = 16;
        else if (key == "ironsight_forward") bit = 1;
        else if (key == "ironsight_right") bit = 2;
        else if (key == "ironsight_up") bit = 4;
        else if (key == "ironsight_zoom") bit = 8;
        if (!bit) continue;
        if (found & bit) return false;
        found |= bit;
        if (bit == 16) { if (data != classname) return false; }
        else if (bit == 8)
        {
            int number{};
            const auto parsed = std::from_chars(data.data(), data.data() + data.size(), number);
            if (parsed.ec != std::errc{} || parsed.ptr != data.data() + data.size() ||
                number < 0 || number > 255) return false;
            value.aimZoom = number;
        }
        else
        {
            double number{};
            const auto parsed = std::from_chars(data.data(), data.data() + data.size(), number);
            if (parsed.ec != std::errc{} || parsed.ptr != data.data() + data.size() ||
                !std::isfinite(number) || !std::isfinite(static_cast<float>(number))) return false;
            // Original atof returns double, then fstp stores float.
            const float field = static_cast<float>(number);
            if (bit == 1) value.aimOffset.x = field;
            else if (bit == 2) value.aimOffset.y = field;
            else value.aimOffset.z = field;
        }
    }
    return tokens.End() && found == 31;
}

bool InventoryClassname(std::string_view text, std::string_view expected) noexcept
{
    if (text.empty() || text.size()>16384 || text.find('\0')!=text.npos) return false;
    Tokens tokens(text);
    std::string_view key,token,data;
    bool found{};
    while (tokens.Next(key))
    {
        if (key.empty() || key=="{" || key=="}" || !tokens.Next(token) || token!="{" ||
            !tokens.Next(token) || token!="data" || !tokens.Next(data) ||
            !tokens.Next(token) || token!="}") return false;
        if (key=="classname")
        {
            if (found || data!=expected) return false;
            found=true;
        }
    }
    return tokens.End() && found;
}

struct File
{
    byte* bytes{};
    int size{};
    void (*release)(void*){};
    ~File() { if (bytes) release(bytes); }
};

bool ClipTexture(std::span<const byte> bytes) noexcept
{
    if (bytes.size() < sizeof(studiohdr_t) ||
        bytes.size() > std::size_t(std::numeric_limits<int>::max())) return false;
    studiohdr_t header;
    std::memcpy(static_cast<void*>(&header), bytes.data(), sizeof(header));
    if (std::memcmp(bytes.data(), "IDST", 4) || header.version != 10 ||
        header.length != static_cast<int>(bytes.size()) || header.numtextures <= 0 ||
        header.texturedataindex < int(sizeof(header)) ||
        header.texturedataindex > header.length ||
        header.numskinref <= 0 || header.numskinfamilies <= 0) return false;
    const auto prefix = std::size_t(header.texturedataindex);
    const auto table = [&](int offset, int count, std::size_t stride) {
        return offset >= int(sizeof(header)) && count > 0 &&
            std::size_t(offset) <= prefix &&
            std::size_t(count) <= (prefix - std::size_t(offset)) / stride;
    };
    if (!table(header.textureindex, header.numtextures, sizeof(mstudiotexture_t)) ||
        !table(header.skinindex, header.numskinref,
            std::size_t(header.numskinfamilies) * sizeof(short))) return false;
    const auto skins = std::size_t(header.numskinref) * std::size_t(header.numskinfamilies);
    for (std::size_t i = 0; i < skins; ++i)
    {
        unsigned short texture;
        std::memcpy(&texture, bytes.data() + header.skinindex + i * sizeof(texture), sizeof(texture));
        if (texture >= header.numtextures) return false;
    }
    // ReHLDS l_studio.cpp reads pixels and 256 RGB palette entries sequentially
    // from texturedataindex. The client also consumes each descriptor's index.
    auto cursor = prefix;
    for (int i = 0; i < header.numtextures; ++i)
    {
        mstudiotexture_t texture;
        std::memcpy(&texture, bytes.data() + header.textureindex +
            std::size_t(i) * sizeof(texture), sizeof(texture));
        if (texture.width <= 0 || texture.height <= 0 ||
            !std::memchr(texture.name, '\0', sizeof(texture.name)) ||
            std::size_t(texture.width) > std::size_t(std::numeric_limits<int>::max()) /
                std::size_t(texture.height)) return false;
        const auto pixels = std::size_t(texture.width) * std::size_t(texture.height);
        constexpr std::size_t PaletteBytes = 256 * 3;
        if (cursor > bytes.size() || pixels > bytes.size() - cursor ||
            PaletteBytes > bytes.size() - cursor - pixels ||
            texture.index < header.texturedataindex || std::size_t(texture.index) > bytes.size() ||
            pixels > bytes.size() - std::size_t(texture.index) ||
            PaletteBytes > bytes.size() - std::size_t(texture.index) - pixels) return false;
        cursor += pixels + PaletteBytes;
    }
    return true;
}
template<class Resources, std::size_t Models, std::size_t Sounds, std::size_t Waves, std::size_t Events,
    std::size_t ClientModels = 0>
ResourceResult PrepareResources(const ResourceAuthority& authority, Resources& output,
    const std::array<ResourcePath, Models>& models, const std::array<ResourcePath, Sounds>& sounds,
    const std::array<ResourcePath, Waves>& waves, const std::array<ResourcePath, Events>& events,
    const ResourcePath& inventory, const ResourcePath& particle, const ResourcePath& clipTexture,
    unsigned sequenceCount, std::string_view classname,
    const std::array<ResourcePath, ClientModels>& clientModels = {}) noexcept
{
    const auto lease = authority;
    const auto current = [&] { return lease.current(lease.context); };
    if (!lease.current || !lease.generation) return {ResourceStatus::InvalidAuthority};
    if (!current()) return {ResourceStatus::Cancelled};
    if (!g_engfuncs.pfnGetFileSize || !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
        !g_engfuncs.pfnPrecacheModel || !g_engfuncs.pfnPrecacheSound ||
        !g_engfuncs.pfnPrecacheEvent || !g_engfuncs.pfnPrecacheGeneric || !g_engfuncs.pfnAllocString)
        return {ResourceStatus::MissingEngine};

    // Existence preflight uses the normal VFS, including PAK entries. Reject
    // the entire static closure before engine precache can fatal on a missing file.
    const auto exists = [&](const char* path) {
        const int size = g_engfuncs.pfnGetFileSize(path);
        return current() && size > 0;
    };
    for (const auto& p : models)
        if (!exists(p.host)) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p.host};
    for (const auto& p : clientModels)
        if (!exists(p.host)) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p.host};
    for (const auto& p : sounds)
    {
        std::array<char, 128> full{};
        std::memcpy(full.data(), "sound/", 6);
        std::memcpy(full.data() + 6, p.host, std::strlen(p.host) + 1);
        if (!exists(full.data())) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p.host};
    }
    for (const auto& p : waves)
        if (!exists(p.host)) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p.host};
    for (const auto& p : events)
        if (!exists(p.host)) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p.host};
    for (const auto* p : {inventory.host, particle.host})
        if (!exists(p)) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p};
    if (clipTexture.host && !exists(clipTexture.host))
        return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, clipTexture.host};
    if constexpr (requires { output.decalDownloads; })
        for (const auto& p : ShotDecals)
            if (!exists(p.host)) return {current() ? ResourceStatus::MissingFile : ResourceStatus::Cancelled, p.host};

    Resources value{};
    value.generation = lease.generation;
    {
        File file{nullptr, 0, g_engfuncs.pfnFreeFile};
        file.bytes = g_engfuncs.pfnLoadFileForMe(inventory.host, &file.size);
        if (!current()) return {ResourceStatus::Cancelled, inventory.host};
        if (!file.bytes || file.size <= 0 || !Metadata(
            {reinterpret_cast<const char*>(file.bytes), static_cast<std::size_t>(file.size)}, classname, value))
            return {ResourceStatus::InvalidMetadata, inventory.host};
    }
    if (!current()) return {ResourceStatus::Cancelled};
    {
        const auto* path = models[0].host;
        File file{nullptr, 0, g_engfuncs.pfnFreeFile};
        file.bytes = g_engfuncs.pfnLoadFileForMe(path, &file.size);
        if (!current()) return {ResourceStatus::Cancelled, path};
        if (!file.bytes || file.size <= 0 || guest::cof::PrepareMagazineSequenceTimes(
            {reinterpret_cast<const std::byte*>(file.bytes), static_cast<std::size_t>(file.size)},
            sequenceCount, value.sequences) != guest::cof::MagazineModelResult::Prepared)
            return {ResourceStatus::InvalidModel, path};
    }
    if (!current()) return {ResourceStatus::Cancelled};

    if (clipTexture.host)
    {
        File file{nullptr, 0, g_engfuncs.pfnFreeFile};
        file.bytes = g_engfuncs.pfnLoadFileForMe(clipTexture.host, &file.size);
        if (!current()) return {ResourceStatus::Cancelled, clipTexture.host};
        if (!file.bytes || file.size <= 0 || !ClipTexture(
            {file.bytes, static_cast<std::size_t>(file.size)}))
            return {ResourceStatus::InvalidModel, clipTexture.host};
    }
    if (!current()) return {ResourceStatus::Cancelled};

    for (std::size_t i = 0; i < models.size(); ++i)
    {
        value.models[i] = g_engfuncs.pfnPrecacheModel(models[i].host);
        if (!current()) return {ResourceStatus::Cancelled, models[i].host};
        if (value.models[i] <= 0) return {ResourceStatus::EngineRejected, models[i].host};
    }
    for (std::size_t i = 0; i < sounds.size(); ++i)
    {
        value.sounds[i] = g_engfuncs.pfnPrecacheSound(sounds[i].host);
        if (!current()) return {ResourceStatus::Cancelled, sounds[i].host};
        if (value.sounds[i] <= 0) return {ResourceStatus::EngineRejected, sounds[i].host};
    }
    for (std::size_t i = 0; i < waves.size(); ++i)
    {
        value.localWaveDownloads[i] = g_engfuncs.pfnPrecacheGeneric(waves[i].host);
        if (!current()) return {ResourceStatus::Cancelled, waves[i].host};
        if (value.localWaveDownloads[i] < 0) return {ResourceStatus::EngineRejected, waves[i].host};
    }
    if constexpr (requires { value.decalDownloads; })
        for (std::size_t i = 0; i < ShotDecals.size(); ++i)
        {
            value.decalDownloads[i] = g_engfuncs.pfnPrecacheGeneric(ShotDecals[i].host);
            if (!current()) return {ResourceStatus::Cancelled, ShotDecals[i].host};
            if (value.decalDownloads[i] < 0) return {ResourceStatus::EngineRejected, ShotDecals[i].host};
        }
    if constexpr (ClientModels > 0)
        for (std::size_t i = 0; i < ClientModels; ++i)
        {
            value.clientModels[i] = g_engfuncs.pfnPrecacheModel(clientModels[i].host);
            if (!current()) return {ResourceStatus::Cancelled, clientModels[i].host};
            if (value.clientModels[i] <= 0) return {ResourceStatus::EngineRejected, clientModels[i].host};
        }
    for (std::size_t i = 0; i < events.size(); ++i)
    {
        value.events[i] = g_engfuncs.pfnPrecacheEvent(1, events[i].host);
        if (!current()) return {ResourceStatus::Cancelled, events[i].host};
        if (!value.events[i]) return {ResourceStatus::EngineRejected, events[i].host};
    }
    for (const auto [path, destination] : {
        std::pair{inventory.host, &value.inventoryDownload},
        std::pair{particle.host, &value.particleDownload}})
    {
        *destination = g_engfuncs.pfnPrecacheGeneric(path);
        if (!current()) return {ResourceStatus::Cancelled, path};
        // Actual PF_precache_generic_I/AddGeneric uses zero-based indices;
        // zero also means an existing model/sound already supplies the file.
        if (*destination < 0) return {ResourceStatus::EngineRejected, path};
    }
    for (const auto [path, destination] : {
        std::pair{models[0].host, &value.viewModelString},
        std::pair{models[1].host, &value.worldModelString},
        std::pair{models[2].host, &value.playerModelString},
        std::pair{inventory.host, &value.inventoryItemString},
        std::pair{particle.host, &value.particleScriptString}})
    {
        *destination = g_engfuncs.pfnAllocString(path);
        if (!current()) return {ResourceStatus::Cancelled, path};
        if (*destination <= 0) return {ResourceStatus::EngineRejected, path};
    }
    output = value;
    return {ResourceStatus::Prepared};
}
}

ResourceResult PrepareFirearmPresentationResources(const ResourceAuthority& authority,guest::cof::Firearm firearm) noexcept
{
    const auto lease=authority;
    const auto paths=guest::cof::FirearmPresentationResources(firearm);
    if(!lease.current||!lease.generation)return {ResourceStatus::InvalidAuthority};
    const auto current=[&]{return lease.current(lease.context);};
    if(!current())return {ResourceStatus::Cancelled};
    if(paths.empty())return {ResourceStatus::InvalidMetadata};
    if(!g_engfuncs.pfnGetFileSize||!g_engfuncs.pfnPrecacheGeneric)return {ResourceStatus::MissingEngine};
    for(const auto* path:paths)
    {
        const auto size=g_engfuncs.pfnGetFileSize(path);
        if(!current())return {ResourceStatus::Cancelled,path};
        if(size<=0)return {ResourceStatus::MissingFile,path};
    }
    for(const auto* path:paths)
    {
        const auto index=g_engfuncs.pfnPrecacheGeneric(path);
        if(!current())return {ResourceStatus::Cancelled,path};
        if(index<0)return {ResourceStatus::EngineRejected,path};
    }
    return {ResourceStatus::Prepared};
}

ResourceResult PreparePistolPresentationResources(const ResourceAuthority& authority,guest::cof::Pistol pistol) noexcept
{
    const auto index=static_cast<unsigned>(pistol);
    return PrepareFirearmPresentationResources(authority,index<guest::cof::PistolKeys.size()?
        static_cast<guest::cof::Firearm>(index):guest::cof::Firearm::Count);
}

ResourceResult PrepareP345Resources(const ResourceAuthority& authority, P345Resources& output) noexcept
{
    return PrepareResources(authority, output, P345Models, P345Sounds, P345LocalWaves, P345Events,
        P345Inventory, P345Particle, P345ClipTexture, 34, "weapon_p345");
}

ResourceResult PrepareRevolverResources(const ResourceAuthority& authority, RevolverResources& output) noexcept
{
    // Actual 22 view sequences; cylinder reload remains its separate state machine.
    return PrepareResources(authority, output, RevolverModels, RevolverSounds, RevolverLocalWaves, RevolverEvents,
        RevolverInventory, RevolverParticle, RevolverClipTexture, 22, "weapon_revolver");
}

ResourceResult PrepareVP70Resources(const ResourceAuthority& authority, VP70Resources& output) noexcept
{
    return PrepareResources(authority, output, VP70Models, VP70Sounds, VP70LocalWaves, VP70Events,
        VP70Inventory, VP70Particle, VP70ClipTexture, 23, "weapon_vp70");
}

ResourceResult PrepareTMPResources(const ResourceAuthority& authority, TMPResources& output) noexcept
{
    return PrepareResources(authority, output, TMPModels, TMPSounds, TMPLocalWaves, TMPEvents,
        TMPInventory, TMPParticle, TMPClipTexture, 16, "weapon_tmp");
}

ResourceResult PrepareMP5Resources(const ResourceAuthority& authority, MP5Resources& output) noexcept
{
    return PrepareResources(authority, output, MP5Models, MP5Sounds, MP5LocalWaves, MP5Events,
        MP5Inventory, MP5Particle, MP5ClipTexture, 20, "weapon_mp5", MP5ClientModels);
}

ResourceResult PrepareM16Resources(const ResourceAuthority& authority, M16Resources& output) noexcept
{
    return PrepareResources(authority, output, M16Models, M16Sounds, M16LocalWaves, M16Events,
        M16Inventory, M16Particle, M16ClipTexture, 38, "weapon_m16", M16ClientModels);
}

ResourceResult PrepareG43Resources(const ResourceAuthority& authority, G43Resources& output) noexcept
{
    return PrepareResources(authority, output, G43Models, G43Sounds, G43LocalWaves, G43Events,
        G43Inventory, G43Particle, G43ClipTexture, 38, "weapon_g43", G43ClientModels);
}
ResourceResult PrepareFamasClientAudio(const ResourceAuthority& authority, bool m16AudioPrepared) noexcept
{
    using namespace guest::cof::resources;
    if (!authority.current || !authority.generation) return {ResourceStatus::InvalidAuthority};
    const auto current=[&] {return authority.current(authority.context);};
    if (!current()) return {ResourceStatus::Cancelled};
    if (!g_engfuncs.pfnGetFileSize || !g_engfuncs.pfnPrecacheSound || !g_engfuncs.pfnPrecacheGeneric)
        return {ResourceStatus::MissingEngine};
    const auto add=[&](const LocalSoundResource& sound) -> ResourceResult {
        char nativePath[128]{};
        if (sound.remoteAsset.size()+7 > sizeof(nativePath)) return {ResourceStatus::InvalidMetadata};
        std::memcpy(nativePath,"sound/",6);
        std::memcpy(nativePath+6,sound.remoteAsset.data(),sound.remoteAsset.size());
        for (const char* path : {static_cast<const char*>(nativePath),sound.localFile.data()})
        {
            const auto length=g_engfuncs.pfnGetFileSize(path);
            if (!current()) return {ResourceStatus::Cancelled,sound.localFile.data()};
            if (length<=0) return {ResourceStatus::MissingFile,sound.localFile.data()};
        }
        const auto native=g_engfuncs.pfnPrecacheSound(sound.remoteAsset.data());
        if (!current()) return {ResourceStatus::Cancelled,sound.remoteAsset.data()};
        if (native<=0) return {ResourceStatus::EngineRejected,sound.remoteAsset.data()};
        const auto local=g_engfuncs.pfnPrecacheGeneric(sound.localFile.data());
        if (!current()) return {ResourceStatus::Cancelled,sound.localFile.data()};
        return {local<0?ResourceStatus::EngineRejected:ResourceStatus::Prepared,sound.localFile.data()};
    };
    for (const auto& sound:FamasAudioResources)
        if (const auto result=add(sound); !result) return result;
    if (!m16AudioPrepared) return add(M16AudioResources.back());
    return {ResourceStatus::Prepared};
}

ResourceResult PrepareFamasResources(const ResourceAuthority& authority, FamasResources& output) noexcept
{
    using namespace guest::cof::resources;
    const auto lease=authority;
    if (!lease.current || !lease.generation) return {ResourceStatus::InvalidAuthority};
    const auto current=[&] {return lease.current(lease.context);};
    if (!current()) return {ResourceStatus::Cancelled};
    if (!g_engfuncs.pfnGetFileSize || !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
        !g_engfuncs.pfnPrecacheModel || !g_engfuncs.pfnAllocString || !g_engfuncs.pfnPrecacheGeneric)
        return {ResourceStatus::MissingEngine};

    FamasResources value{};
    value.generation=lease.generation;
    const auto note=[&](FamasResourcePart part,ResourceResult result) noexcept {
        const auto i=static_cast<unsigned>(part);
        value.parts[i]=result;
        if (result) value.preparedParts|=1u<<i;
    };
    const auto size=[&](const char* path) noexcept {
        if (!current()) return 0;
        const int bytes=g_engfuncs.pfnGetFileSize(path);
        return current()?bytes:0;
    };
    const auto header=[](const File& file) noexcept {
        if (!file.bytes || file.size<int(sizeof(studiohdr_t))) return false;
        studiohdr_t h;
        std::memcpy(static_cast<void*>(&h),file.bytes,sizeof(h));
        return !std::memcmp(file.bytes,"IDST",4) && h.version==10 && h.length==file.size;
    };
    // Preflight the complete mechanical closure before engine registration.
    for (unsigned i=0;i<2;++i)
    {
        const char* path=FamasModels[i].host;
        if (size(path)<=0) return {current()?ResourceStatus::MissingFile:ResourceStatus::Cancelled,path};
        File file{nullptr,0,g_engfuncs.pfnFreeFile};
        file.bytes=g_engfuncs.pfnLoadFileForMe(path,&file.size);
        if (!current()) return {ResourceStatus::Cancelled,path};
        if (!header(file)) return {ResourceStatus::InvalidModel,path};
        if (!i)
        {
            const auto times=guest::cof::PrepareAvailableMagazineSequenceTimes(
                {reinterpret_cast<const std::byte*>(file.bytes),static_cast<std::size_t>(file.size)},
                24,value.sequences);
            if (times==guest::cof::MagazineModelResult::InvalidModel)
                return {ResourceStatus::InvalidModel,path};
            note(FamasResourcePart::SequenceTimes,
                {times==guest::cof::MagazineModelResult::Prepared?ResourceStatus::Prepared:ResourceStatus::InvalidModel,path});
        }
    }
    if (size(FamasInventory.host)<=0)
        return {current()?ResourceStatus::MissingFile:ResourceStatus::Cancelled,FamasInventory.host};
    {
        File file{nullptr,0,g_engfuncs.pfnFreeFile};
        file.bytes=g_engfuncs.pfnLoadFileForMe(FamasInventory.host,&file.size);
        if (!current()) return {ResourceStatus::Cancelled,FamasInventory.host};
        if (!file.bytes || file.size<=0) return {ResourceStatus::InvalidMetadata,FamasInventory.host};
        const std::string_view text{reinterpret_cast<const char*>(file.bytes),static_cast<std::size_t>(file.size)};
        if (!InventoryClassname(text,"weapon_famas"))
            return {ResourceStatus::InvalidMetadata,FamasInventory.host};
        struct Aim {Vector aimOffset{};int aimZoom{};} aim;
        const bool known=Metadata(text,"weapon_famas",aim);
        if (known) {value.aimOffset=aim.aimOffset;value.aimZoom=aim.aimZoom;}
        note(FamasResourcePart::Aim,
            {known?ResourceStatus::Prepared:ResourceStatus::InvalidMetadata,FamasInventory.host});
    }
    if (!current()) return {ResourceStatus::Cancelled};
    for (unsigned i=0;i<2;++i)
    {
        value.models[i]=g_engfuncs.pfnPrecacheModel(FamasModels[i].host);
        if (!current()) return {ResourceStatus::Cancelled,FamasModels[i].host};
        if (value.models[i]<=0) return {ResourceStatus::EngineRejected,FamasModels[i].host};
    }
    for (const auto [path,destination]:{
        std::pair{FamasModels[0].host,&value.viewModelString},
        std::pair{FamasModels[1].host,&value.worldModelString},
        std::pair{FamasInventory.host,&value.inventoryItemString}})
    {
        *destination=g_engfuncs.pfnAllocString(path);
        if (!current()) return {ResourceStatus::Cancelled,path};
        if (*destination<=0) return {ResourceStatus::EngineRejected,path};
    }
    value.inventoryDownload=g_engfuncs.pfnPrecacheGeneric(FamasInventory.host);
    if (!current()) return {ResourceStatus::Cancelled,FamasInventory.host};
    if (value.inventoryDownload<0) return {ResourceStatus::EngineRejected,FamasInventory.host};

    constexpr std::array modelParts{FamasResourcePart::PlayerModel,FamasResourcePart::NullModel,
        FamasResourcePart::ShellModel,FamasResourcePart::ClipModel};
    for (unsigned i=2;i<FamasModels.size();++i)
    {
        const char* path=FamasModels[i].host;
        const auto part=modelParts[i-2];
        if (size(path)<=0)
        {
            if (!current()) return {ResourceStatus::Cancelled,path};
            note(part,{ResourceStatus::MissingFile,path});continue;
        }
        {
            File file{nullptr,0,g_engfuncs.pfnFreeFile};
            file.bytes=g_engfuncs.pfnLoadFileForMe(path,&file.size);
            if (!current()) return {ResourceStatus::Cancelled,path};
            if (!header(file)) {note(part,{ResourceStatus::InvalidModel,path});continue;}
        }
        if (!current()) return {ResourceStatus::Cancelled,path};
        value.models[i]=g_engfuncs.pfnPrecacheModel(path);
        if (!current()) return {ResourceStatus::Cancelled,path};
        if (value.models[i]<=0) {note(part,{ResourceStatus::EngineRejected,path});continue;}
        if (i==static_cast<unsigned>(FamasModel::Player))
        {
            value.playerModelString=g_engfuncs.pfnAllocString(path);
            if (!current()) return {ResourceStatus::Cancelled,path};
            if (value.playerModelString<=0) {note(part,{ResourceStatus::EngineRejected,path});continue;}
        }
        note(part,{ResourceStatus::Prepared,path});
    }
    constexpr std::array soundParts{FamasResourcePart::LegacyFire,FamasResourcePart::FirstDraw,
        FamasResourcePart::ItemGet,FamasResourcePart::Fire};
    for (unsigned i=0;i<FamasSounds.size();++i)
    {
        const char* path=FamasSounds[i].host;
        std::array<char,128> full{};
        const auto length=std::strlen(path);
        if (length>=full.size()-6) return {ResourceStatus::InvalidMetadata,path};
        std::memcpy(full.data(),"sound/",6);std::memcpy(full.data()+6,path,length+1);
        if (!g_engfuncs.pfnPrecacheSound)
        {note(soundParts[i],{ResourceStatus::MissingEngine,path});continue;}
        if (size(full.data())<=0)
        {
            if (!current()) return {ResourceStatus::Cancelled,path};
            note(soundParts[i],{ResourceStatus::MissingFile,path});continue;
        }
        value.sounds[i]=g_engfuncs.pfnPrecacheSound(path);
        if (!current()) return {ResourceStatus::Cancelled,path};
        note(soundParts[i],{value.sounds[i]>0?ResourceStatus::Prepared:ResourceStatus::EngineRejected,path});
    }
    if (!current()) return {ResourceStatus::Cancelled};
    output=value;
    return {ResourceStatus::Prepared};
}

ResourceResult PrepareShotgunCoreResources(const ResourceAuthority& authority, ShotgunCoreResources& output) noexcept
{
    using namespace guest::cof::resources;
    constexpr std::array<ResourcePath, 0> noClientResources{};
    return PrepareResources(authority, output, ShotgunCoreModels, ShotgunCoreSounds,
        noClientResources, noClientResources, ShotgunCoreInventory, ShotgunCoreParticle,
        {}, guest::cof::ShotgunSequenceCount, "weapon_shotgun");
}
ResourceResult PrepareShotgunResources(const ResourceAuthority& authority, ShotgunResources& output) noexcept
{
    return PrepareResources(authority, output, ShotgunModels, ShotgunSounds,
        ShotgunLocalWaves, ShotgunEvents, ShotgunInventory, ShotgunParticle,
        {}, guest::cof::ShotgunSequenceCount, "weapon_shotgun");
}

ResourceResult PrepareGlockResources(const ResourceAuthority& authority, GlockResources& output) noexcept
{
    return PrepareResources(authority, output, GlockModels, GlockSounds, GlockLocalWaves, GlockEvents,
        GlockInventory, GlockParticle, GlockClipTexture, 43, "weapon_glock");
}
}
