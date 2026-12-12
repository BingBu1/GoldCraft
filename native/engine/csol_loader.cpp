#include "precompiled.h"
#include "csol_loader.h"
#include "csol_sequence_guard.h"
#include "model_load_profile.h"
#include "csol_studio_resources.h"
#include "csol_dependency_cache.hpp"
#include "../csol/model_codec.hpp"
#include "../csol/sprite_codec.hpp"
#include "../csol/dependencies.hpp"
#include "../csol/parts.hpp"
#include "../csol/sequences.hpp"
#include "../csol/sequence_safety.hpp"
#include "../csol/sequence_owners.hpp"
#include "../csol/scenario/custom/body_stains.hpp"
#include "../csol/material_source.hpp"
#include "../guest/cof/resource_catalog.hpp"
#include <chrono>
#include <set>
#include <limits>
#include <optional>
#ifdef _WIN32
#include <bcrypt.h>
#pragma comment(lib,"bcrypt.lib")
#endif

namespace
{
using namespace goldcraft::csol_resources;
DependencyCache dependencyCache;
using goldcraft::filesystem::ResourceStamp;
using goldcraft::filesystem::ResourceStampAPI;

const ResourceStampAPI* ResourceMetadata()
{
    if(!g_FileSystemFactory)return nullptr;
    const auto* api=reinterpret_cast<const ResourceStampAPI*>(
        g_FileSystemFactory(goldcraft::filesystem::ResourceStampVersion,nullptr));
    return api && api->size==sizeof(*api) && api->query && api->opened?api:nullptr;
}

using StudioName=std::array<char,64>;
struct StudioRegistration
{
    ResourceStamp identity;
    std::vector<StudioName> groups,sounds;
    bool externalTexture{},embedded{},checkSequences{};
};

// One map only. Retain names and decisions, never decoded data or engine owners.
struct StudioRegistrations
{
    static constexpr std::size_t MaxModels=2048, MaxBytes=4*1024*1024;
    std::unordered_map<std::string,StudioRegistration> models;
    std::size_t bytes{};
};
StudioRegistrations registrations;

// A batch is one synchronous PrecacheModelSpecifiedFiles pass. Its raw data
// is released at the end; only bounded dependency lists survive a map change.
struct ResourceBatch
{
    struct Input {Stamp stamp;std::shared_ptr<const std::vector<std::byte>> bytes;};
    std::unordered_map<std::string,Input> inputs;
    std::set<std::string> advertised,registeredHands;
    std::size_t retained{},reads{},readBytes{},models{},hits{},rebuilt{};
    const goldcraft::filesystem::ResourceStampAPI* metadata=nullptr;
    std::chrono::steady_clock::time_point started=std::chrono::steady_clock::now();

    ResourceBatch():metadata(ResourceMetadata()){}

    Stamp Metadata(const std::string& name,FileHandle_t file=nullptr) const
    {
        Stamp stamp{true,true,false};
        if(metadata)
        {
            const bool ok=file?metadata->opened(g_pFileSystem,file,&stamp.identity,sizeof(stamp.identity))!=0:
                metadata->query(g_pFileSystem,name.c_str(),&stamp.identity,sizeof(stamp.identity))!=0;
            stamp.metadata=stamp.reusable=ok;
        }
        return stamp;
    }

    bool Exists(const std::string& name)
    {
        const auto found=inputs.find(name);
        if(found!=inputs.end())return found->second.stamp.exists;
        const bool exists=FS_FileExists(name.c_str())!=0;
        if(inputs.size()<65536)inputs.emplace(name,Input{Stamp{exists},{}});
        return exists;
    }

    std::vector<std::byte> Read(const std::string& name)
    {
        auto found=inputs.find(name);
        if(found!=inputs.end() && found->second.bytes)return *found->second.bytes;
        auto file=FS_Open(name.c_str(),"rb");
        if(!file)throw std::runtime_error("missing resource: "+name);
        const auto before=Metadata(name,file);
        const auto size=FS_Size(file);
        if(size<1 || size>128*1024*1024){FS_Close(file);throw std::runtime_error("resource size outside budget");}
        std::vector<std::byte> bytes;
        try
        {
            bytes.resize(size);
            if(FS_Read(bytes.data(),size,1,file)!=size)throw std::runtime_error("short resource read");
        }
        catch(...){FS_Close(file);throw;}
        const auto after=Metadata(name,file);
        FS_Close(file);++reads;readBytes+=bytes.size();
        if(before.metadata && after.metadata && before!=after)
            throw std::runtime_error("resource changed during dependency preparation: "+name);
        Stamp stamp=before.metadata && before==after?after:Stamp{true,true,false};
#ifdef _WIN32
        if(!stamp.metadata)stamp.reusable=BCryptHash(BCRYPT_SHA256_ALG_HANDLE,nullptr,0,
            reinterpret_cast<PUCHAR>(bytes.data()),static_cast<ULONG>(bytes.size()),
            stamp.digest.data(),static_cast<ULONG>(stamp.digest.size()))>=0;
#endif
        if(found!=inputs.end() && found->second.stamp.read && !found->second.stamp.reusable)
            stamp.reusable=false;
        if(found!=inputs.end() && found->second.stamp.read && found->second.stamp.reusable && stamp.reusable)
        {
            // A provider failure changes the validation method, not necessarily
            // the resource. Keep the parsed result but do not retain this entry.
            if(found->second.stamp.metadata!=stamp.metadata)stamp.reusable=false;
            else if(found->second.stamp!=stamp)
                throw std::runtime_error("resource changed during dependency preparation: "+name);
        }
        if(found!=inputs.end() || inputs.size()<65536)
        {
            auto& input=inputs[name];input.stamp=stamp;
            constexpr std::size_t budget=64u*1024u*1024u;
            if(bytes.size()<=budget-retained)
            {
                input.bytes=std::make_shared<const std::vector<std::byte>>(bytes);
                retained+=bytes.size();
            }
        }
        return bytes;
    }

    Stamp Probe(const std::string& name,bool content)
    {
        auto found=inputs.find(name);
        // A successful query already resolved and opened the exact VFS winner.
        // Do not precede it with a second path walk just to prove existence.
        if(content && (found==inputs.end()?inputs.size()<65536:
            found->second.stamp.exists && !found->second.stamp.read))
        {
            const auto stamp=Metadata(name);
            if(stamp.metadata)
            {
                inputs[name].stamp=stamp;
                return stamp;
            }
        }
        // Provider failure is not evidence of absence. Preserve the ordinary
        // existence/content fallback, including the transaction capacity cap.
        if(!Exists(name))return Stamp{false};
        if(!content)return Stamp{true};
        found=inputs.find(name);
        if(found==inputs.end() || !found->second.stamp.read)
        {
            Read(name);found=inputs.find(name);
        }
        // Hitting a batch budget disables reuse; it never drops dependencies.
        return found==inputs.end()?Stamp{true,true,false}:found->second.stamp;
    }
};
std::unique_ptr<ResourceBatch> resourceBatch;
}

guest::cof::StudioSoundDependency GoldCraftStudioSoundResource(const char* model,int event,const char* sample)
{
    if(!model || !sample)return {};
    return guest::cof::resources::StudioLocalSoundDependency(model,event,
        std::string_view(sample,strnlen(sample,64)));
}

void GoldCraftResetStudioRegistrations()
{
    registrations={};
    resourceBatch.reset();
}

void GoldCraftBeginCsolResources()
{
    resourceBatch=std::make_unique<ResourceBatch>();
}

void GoldCraftEndCsolResources()
{
    registrations={};
    if(!resourceBatch)return;
    const auto& batch=*resourceBatch;
    // Mod_ForName may evict studio cache storage. Register only after the
    // outer pass releases every borrowed header used by its sound collector.
    for(const auto& donor:batch.registeredHands)PF_precache_model_I(donor.c_str());
    if(batch.models)
        Con_Printf("CSOL: dependencies models=%u cache_hits=%u rebuilt=%u downloads=%u reads=%u (%.1f MiB) time=%.3fs\n",
            unsigned(batch.models),unsigned(batch.hits),unsigned(batch.rebuilt),unsigned(batch.advertised.size()),
            unsigned(batch.reads),double(batch.readBytes)/(1024.0*1024.0),
            std::chrono::duration<double>(std::chrono::steady_clock::now()-batch.started).count());
    resourceBatch.reset();
}

namespace
{
bool EmbeddedDependencies(const studiohdr_t* header)
{
    bool special=false;
    if(header->textureindex>0 && header->numtextures>0 && header->textureindex<=header->length &&
        size_t(header->numtextures)<=(header->length-header->textureindex)/sizeof(mstudiotexture_t))
    {
        const auto* textures=(const mstudiotexture_t*)((const byte*)header+header->textureindex);
        // CSO authors use both CSO_HighQ_* and cso_highq_* names. Match the
        // dependency resolver so embedded textures cannot hide event sounds.
        for(int i=0;i<header->numtextures;++i)special|=textures[i].name[0]=='$' || textures[i].name[0]=='#' || textures[i].name[0]=='@' || !Q_strnicmp(textures[i].name,"cso_",4);
    }
    // Numeric 5008 footsteps name no WAV and need no external textures.
    // Admit them from the loaded model so generic bosses use the same closure
    // and cache as other CSO resources (client 02A419D6..02A41A97).
    if(!special && header->length>=sizeof(studiohdr_t) && header->seqindex>0 &&
        header->seqindex<=header->length && header->numseq>0 && header->numseq<=2048 &&
        size_t(header->numseq)<=(header->length-header->seqindex)/sizeof(mstudioseqdesc_t))
    {
        const auto* sequences=reinterpret_cast<const mstudioseqdesc_t*>(
            reinterpret_cast<const byte*>(header)+header->seqindex);
        for(int i=0;i<header->numseq && !special;++i)
        {
            const auto& sequence=sequences[i];
            if(sequence.eventindex<0 || sequence.eventindex>header->length ||
                sequence.numevents<0 || sequence.numevents>4096 ||
                size_t(sequence.numevents)>(header->length-sequence.eventindex)/sizeof(mstudioevent_t))continue;
            const auto* events=reinterpret_cast<const mstudioevent_t*>(
                reinterpret_cast<const byte*>(header)+sequence.eventindex);
            for(int e=0;e<sequence.numevents && !special;++e)
                special=events[e].event==5008 && events[e].options[0]!='#';
        }
    }
    return special;
}

void PrecacheDependencies(const char* name,bool embedded)
{
    static_assert(offsetof(studiohdr_t,numtextures)==180 && offsetof(studiohdr_t,numseq)==164);
    static_assert(sizeof(mstudiotexture_t)==80 && sizeof(mstudioseqdesc_t)==176 && sizeof(mstudioevent_t)==76);
    std::optional<ResourceBatch> standalone;
    auto& batch=resourceBatch?*resourceBatch:standalone.emplace();
    const auto exists=[&](const std::string& file){return batch.Exists(file);};
    const std::string model=name,json=model.substr(0,model.size()-4)+".json";
    const bool special=model=="models/v_tknifeex2.mdl" ||
        exists(model.substr(0,model.size()-4)+"_hands.json") || exists(json) ||
        exists(csol::ResolveModelMaterialSource(model,exists)) || exists(csol::ModelSourceDescriptor(model)) ||
        !csol::PartsProfile(model).Actions.empty()
        || !csol::SequenceFiles(model,exists).empty() || embedded;
    if(!special)return;
    try
    {
        ++batch.models;
        const auto probe=[&](const std::string& file,bool content){return batch.Probe(file,content);};
        Result handModels;
        auto files=dependencyCache.Find(model,probe,&handModels);
        if(files)++batch.hits;
        else
        {
            ++batch.rebuilt;
            Inputs inputs;
            const auto trackedExists=[&](const std::string& file)
            {
                const auto stamp=probe(file,false);
                if(!inputs[file].read)inputs[file]=stamp;
                return stamp.exists;
            };
            const auto read=[&](const std::string& file)
            {
                auto bytes=batch.Read(file);inputs[file]=probe(file,true);return bytes;
            };
            auto plan=csol::WeaponPresentationDependencies(model,read,trackedExists);
            files=std::make_shared<const Files>(std::move(plan.files));
            handModels=std::make_shared<const Files>(std::move(plan.handModels));
            dependencyCache.Store(model,files,std::move(inputs),probe,handModels);
        }
        if(handModels)batch.registeredHands.insert(handModels->begin(),handModels->end());
        for(const auto& file:*files)
            if(file!=model && (!handModels || !std::binary_search(handModels->begin(),handModels->end(),file)) &&
               batch.advertised.insert(file).second)PF_precache_generic_I(file.c_str());
        if(!resourceBatch)for(const auto& donor:batch.registeredHands)PF_precache_model_I(donor.c_str());

    }
    catch(const std::exception& error){Sys_Error("CSOL dependency preparation failed: %s: %s",name,error.what());}
}

}

void GoldCraftCsolSequenceDelta(delta_t* delta)
{
    // These descriptions are sent to clients and must be final before JIT.
    // Keep appended player sequences >=256 from wrapping on the wire.
    for(int i=0;i<delta->fieldCount;++i)
    {
        auto& field=delta->pdd[i];
        if(!Q_strcmp(field.fieldName,"sequence") || !Q_strcmp(field.fieldName,"gaitsequence"))
        {
            field.fieldType=DT_INTEGER;
            field.significant_bits=16;
            field.premultiply=field.postmultiply=1.0f;
        }
    }

    namespace custom = csol::scenario::custom;
    if (Q_strcmp(delta->conditionalencodename, "Entity_Encode") &&
        Q_strcmp(delta->conditionalencodename, "Player_Encode")) return;
    if (!delta->dynamic || delta->fieldCount >= DELTA_MAX_FIELDS) return;

    // The wire description carries its SDK offset. Use our own field name so
    // the game DLL can distinguish this capability from an installed delta.lst.
    constexpr int offset = offsetof(entity_state_t, fuser4);
    static_assert(offset == 288 && sizeof(entity_state_t) == 340);
    for (int i = 0; i < delta->fieldCount; ++i)
        if (delta->pdd[i].fieldOffset == offset) return;

    const auto size = static_cast<std::size_t>(delta->fieldCount);
    auto* fields = static_cast<delta_description_t*>(Mem_ZeroMalloc(sizeof(delta_description_t) * (size + 1)));
    Q_memcpy(fields, delta->pdd, sizeof(delta_description_t) * size);
    auto& stain = fields[size];
    Q_strlcpy(stain.fieldName, custom::BodyStainDeltaField);
    stain.fieldType = DT_INTEGER;
    stain.fieldOffset = offset;
    stain.fieldSize = 1;
    stain.significant_bits = custom::BodyStainFieldBits;
    stain.premultiply = stain.postmultiply = 1.0f;
    Mem_Free(delta->pdd);
    delta->pdd = fields;
    ++delta->fieldCount;
}

namespace
{
bool AppendName(std::vector<StudioName>& names,const char (&value)[64])
{
    if(names.size()>=4096)return false;
    std::memcpy(names.emplace_back().data(),value,sizeof(value));
    return true;
}

// Called only after the complete sequence reader has accepted the file.
// Check every consumer before publishing any part of the registration.
bool InspectRegistration(std::span<const std::byte> bytes,StudioRegistration* record)
{
    if(bytes.size()<sizeof(studiohdr_t))return false;
    const auto* h=reinterpret_cast<const studiohdr_t*>(bytes.data());
    if(h->numtextures<0 || h->numtextures>4096 ||
        h->length>std::numeric_limits<int>::max()-1280*h->numtextures)return false;
    const auto retained=h->textureindex?h->texturedataindex:h->length;
    if(retained<int(sizeof(*h)) || retained>h->length || std::size_t(h->length)>bytes.size())return false;
    const auto prefix=bytes.first(std::size_t(retained));
    const auto array=[&](int offset,int count,std::size_t size)
    {
        if(offset<0 || count<0)return false;
        if(!count)return true;
        return offset>=int(sizeof(studiohdr_t)) && std::size_t(offset)<=prefix.size() &&
            std::size_t(count)<=(prefix.size()-std::size_t(offset))/size;
    };
    // These are all raw-header consumers in PrecacheModelSpecifiedFiles.
    // Validate them together before advertising anything, so fallback never
    // duplicates an already emitted subset of the resource list.
    if(!array(h->textureindex,h->numtextures,sizeof(mstudiotexture_t)) ||
        !array(h->seqgroupindex,h->numseqgroups,sizeof(mstudioseqgroup_t)) ||
        !array(h->seqindex,h->numseq,sizeof(mstudioseqdesc_t)))return false;
    for(int i=1;i<h->numseqgroups;++i)
    {
        mstudioseqgroup_t group;
        std::memcpy(&group,prefix.data()+h->seqgroupindex+std::size_t(i)*sizeof(group),sizeof(group));
        if(!std::memchr(group.name,0,sizeof(group.name)))return false;
        if(record && group.name[0] && !AppendName(record->groups,group.name))return false;
    }
    for(int i=0;i<h->numseq;++i)
    {
        mstudioseqdesc_t sequence;
        std::memcpy(&sequence,prefix.data()+h->seqindex+std::size_t(i)*sizeof(sequence),sizeof(sequence));
        if(!array(sequence.eventindex,sequence.numevents,sizeof(mstudioevent_t)))return false;
        for(int e=0;e<sequence.numevents;++e)
        {
            mstudioevent_t event;
            std::memcpy(&event,prefix.data()+sequence.eventindex+std::size_t(e)*sizeof(event),sizeof(event));
            if(event.event!=5004)continue;
            if(!std::memchr(event.options,0,sizeof(event.options)))return false;
            if(record && event.options[0] && !AppendName(record->sounds,event.options))return false;
        }
    }
    if(record)
    {
        record->externalTexture=!h->textureindex;
        record->embedded=EmbeddedDependencies(h);
        record->checkSequences=!csol::HasSequenceSafetyMarker(bytes);
    }
    return true;
}
}

void GoldCraftPrecacheCsolResources(const char* name,studiohdr_t* header)
{
    PrecacheDependencies(name,EmbeddedDependencies(header));
}

void GoldCraftStudioSource::Read(FileHandle_t file,void* buffer,int length)
{
    const auto* api=ResourceMetadata();
    const bool before=api && api->opened(g_pFileSystem,file,&identity,sizeof(identity));
    const int read=FS_Read(buffer,length,1,file);
    ResourceStamp after{};
    stable=before && length>0 && read==length && identity.length==unsigned(length) &&
        FS_IsOk(file) && api->opened(g_pFileSystem,file,&after,sizeof(after)) && identity==after;
}


bool GoldCraftTryStudioRegistration(const char* path,const char* advertised,const cvar_t& sounds)
{
    if(!resourceBatch || !resourceBatch->metadata)return false;
    const auto found=registrations.models.find(path);
    if(found==registrations.models.end())return false;
    const auto& record=found->second;
    ResourceStamp now{};
    if(!resourceBatch->metadata->query(g_pFileSystem,path,&now,sizeof(now)) || now!=record.identity)
        return false;
    // Only unexpanded models can enter this table. An adjacent SEQ might have
    // appeared since decoding. Packed models never append sidecar sequences.
    if(record.checkSequences && !csol::SequenceFiles(path,[](const std::string& file){
        return FS_FileExists(file.c_str())!=0;
    }).empty())return false;

    goldcraft::model_profile::Scope profile(goldcraft::model_profile::Stage::Registration);
    if(record.externalTexture)goldcraft::studio::ExternalTexture(advertised);
    for(const auto& group:record.groups)goldcraft::studio::SequenceGroup(group.data());
    PrecacheDependencies(advertised,record.embedded);
    if(sounds.value)
        for(const auto& sound:record.sounds)goldcraft::studio::Sound(advertised,sound.data());
    return true;
}

namespace
{
// Routing and conversion only. Both private callers immediately run complete
// safety preparation before exposing a header or publishing a cache owner.
std::vector<std::byte> DecodeStudioForLoad(std::span<std::byte> bytes, const char* name)
{
    goldcraft::model_profile::Scope profile(goldcraft::model_profile::Stage::Decode);
    try
    {
        if (csol::DecodeStudioModel(bytes))
            Con_DPrintf("CSOL: decoded model %s\n", name);
        // A marker is not a proof. The complete consumer validates even a
        // partial/corrupt marker; packed numbering must not trigger SEQ append.
        if(csol::HasSequenceSafetyMarker(bytes))return {};
        csol::SequenceSafetyView safety;
        constexpr auto policy=csol::SequenceReadPolicy::AllowUnsupportedTracks;
        const auto stored=[&] {
            goldcraft::model_profile::Scope profile(goldcraft::model_profile::Stage::DecodeSafety);
            return csol::ReadSequenceSafety(bytes,safety,policy);
        }();
        if(stored==csol::SequenceSafetyStatus::Invalid)
            throw std::runtime_error("invalid studio sequence safety data");
        const auto files=csol::SequenceFiles(name,[](const std::string& path){return FS_FileExists(path.c_str())!=0;});
        if(files.empty())return {};
        std::vector<std::vector<std::byte>> sequences;
        for(const auto& path:files)
        {
            auto file=FS_Open(path.c_str(),"rb");if(!file)throw std::runtime_error("missing SEQ file");
            const auto size=FS_Size(file);
            if(size<8 || size>128*1024*1024){FS_Close(file);throw std::runtime_error("SEQ size outside budget");}
            std::vector<std::byte> data;
            try{data.resize(size);if(FS_Read(data.data(),size,1,file)!=size)throw std::runtime_error("short SEQ read");}
            catch(...){FS_Close(file);throw;}
            FS_Close(file);sequences.push_back(std::move(data));
        }
        auto result=csol::AppendSequences(bytes,sequences,policy);
        if(!csol::HasSequenceSafetyMarker(result))
            throw std::runtime_error("converted studio model lacks sequence safety data");
        Con_DPrintf("CSOL: %s appended %u SEQ files\n",name,unsigned(files.size()));
        return result;
    }
    catch (const std::exception& error)
    {
        Sys_Error("CSOL: cannot load model %s: %s", name, error.what());
    }
    return {};
}
}

void GoldCraftDecodeAndLoadStudio(model_t* model,std::span<std::byte> bytes,const GoldCraftStudioSource* source)
{
    auto expanded=DecodeStudioForLoad(bytes,model->name);
    GoldCraftLoadStudioOwned(model,expanded.empty()?bytes:std::span<std::byte>(expanded));
    if(!source || !source->stable || !expanded.empty() || resourceBatch ||
        registrations.models.size()>=StudioRegistrations::MaxModels)return;
    try
    {
        StudioRegistration record;
        record.identity=source->identity;
        if(!InspectRegistration(bytes,&record))return;
        const auto cost=sizeof(record)+sizeof(model->name)+128+
            (record.groups.capacity()+record.sounds.capacity())*sizeof(StudioName);
        if(cost<=StudioRegistrations::MaxBytes-registrations.bytes &&
            registrations.models.try_emplace(model->name,std::move(record)).second)
            registrations.bytes+=cost;
    }
    catch(const std::bad_alloc&)
    {
        // Optional acceleration. The existing complete read remains available.
    }
}

GoldCraftStudioResourceFile::~GoldCraftStudioResourceFile()
{
    if(file_)Mem_Free(file_);
}

bool GoldCraftStudioResourceFile::Load(model_t* model)
{
    if(file_ || header_)return false;
    int length=0;
    {
        goldcraft::model_profile::Scope profile(goldcraft::model_profile::Stage::FileRead);
        file_=COM_LoadFileForMe(model->name,&length);
    }
    if(!file_ || length<int(sizeof(studiohdr_t)))return false;
    try
    {
        auto bytes=std::span<std::byte>(reinterpret_cast<std::byte*>(file_),std::size_t(length));
        expanded_=DecodeStudioForLoad(bytes,model->name);
        if(!expanded_.empty())bytes=expanded_;
        {
            goldcraft::model_profile::Scope profile(goldcraft::model_profile::Stage::Prepare);
            csol::PreparedSequenceModel::Read(bytes,csol::SequenceReadPolicy::AllowUnsupportedTracks);
        }
        if(!InspectRegistration(bytes,nullptr))return false;
        header_=reinterpret_cast<studiohdr_t*>(bytes.data());
        return true;
    }
    catch(const std::exception&)
    {
        // The ordinary loader remains the authority for unsupported input and
        // its diagnostics. No resource has been advertised on this path yet.
        return false;
    }
}

bool GoldCraftLoadCsolSprite(model_t* model, std::span<const std::byte> bytes)
{
    if (bytes.size() < 8 || bytes[4] != std::byte{3})
        return false;
    try
    {
        const auto source = csol::DecodeSpriteV3(bytes, false);
        const int count = (int)source.Frames.size();
        const int size = sizeof(msprite_t) + (count - 1) * sizeof(mspriteframedesc_t);
        auto* sprite = static_cast<msprite_t*>(Hunk_AllocName(size, loadname));
        Q_memset(sprite, 0, size);
        sprite->type = source.Type;
        sprite->texFormat = source.Format;
        sprite->maxwidth = source.Width;
        sprite->maxheight = source.Height;
        sprite->numframes = count;
        sprite->beamlength = source.BeamLength;
        for (int i = 0; i < count; ++i)
        {
            auto* frame = static_cast<mspriteframe_t*>(Hunk_AllocName(sizeof(mspriteframe_t), loadname));
            Q_memset(frame, 0, sizeof(*frame));
            frame->width = source.Width;
            frame->height = source.Height;
            frame->left = -(int)source.Width / 2;
            frame->right = frame->left + source.Width;
            frame->up = (int)source.Height / 2;
            frame->down = frame->up - source.Height;
            sprite->frames[i].type = SPR_SINGLE;
            sprite->frames[i].frameptr = frame;
        }
        model->cache.data = sprite;
        model->type = mod_sprite;
        model->synctype = (synctype_t)source.SyncType;
        model->numframes = count;
        model->flags = 0;
        model->mins[0] = model->mins[1] = -(int)source.Width / 2;
        model->maxs[0] = model->maxs[1] = (int)source.Width / 2;
        model->mins[2] = -(int)source.Height / 2;
        model->maxs[2] = (int)source.Height / 2;
        Con_DPrintf("CSOL: loaded SPR v3 %s (%d frames)\n", model->name, count);
    }
    catch (const std::exception& error)
    {
        Sys_Error("CSOL: cannot load sprite %s: %s", model->name, error.what());
    }
    return true;
}
