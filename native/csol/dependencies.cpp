// SPDX-License-Identifier: GPL-3.0-or-later
#include "dependencies.hpp"
#include "model_codec.hpp"
#include "model_json.hpp"
#include "events.hpp"
#include "parts.hpp"
#include "sequences.hpp"
#include "texture_model.hpp"
#include "weapons/weapon_resources.hpp"
#include "weapons/melee_resources.hpp"
#include "weapons/balrog3_resources.hpp"
#include "studio_sound.hpp"
#include "../guest/cof/resource_catalog.hpp"
#include "material_source.hpp"
#include <rapidjson/document.h>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <set>
#include <sstream>
#include <stdexcept>
namespace csol
{
namespace
{
std::string Lower(std::string s){for(auto& c:s)c=char(std::tolower(static_cast<unsigned char>(c)));return s;}
bool Safe(const std::string& s,size_t pathLimit)
{
    if(s.empty() || s.front()=='/' || s.front()=='\\' || s.find("..")!=s.npos)return false;
    for(unsigned char c:s)if(c<32 || c==':' || c=='\\' || c=='"' || c=='*' || c=='?')return false;
    return s.size()<=pathLimit;
}
int Word(const std::vector<std::byte>& b,size_t at)
{if(at>b.size() || b.size()-at<4)throw std::runtime_error("truncated studio dependency record");int n{};memcpy(&n,b.data()+at,4);return n;}
std::string Name(const std::vector<std::byte>& b,size_t at,size_t count)
{if(at>b.size() || count>b.size()-at)throw std::runtime_error("truncated studio dependency name");const char* s=(const char*)b.data()+at;return {s,strnlen(s,count)};}
std::string Text(const ResourceReader& read,const std::string& file){const auto b=read(file);return {(const char*)b.data(),b.size()};}
size_t Record(const std::vector<std::byte>& b,int at,int index,int count,size_t stride)
{
    if(at<0 || count<0 || count>4096 || index<0 || index>=count || size_t(at)>b.size() || size_t(count)>(b.size()-at)/stride)throw std::runtime_error("studio dependency table out of bounds");
    return size_t(at)+size_t(index)*stride;
}
}
std::string ExternalTexture(const std::string& model,std::string texture,bool replacement,const ResourceExists& exists)
{
    const auto source=ResolveTextureSource({model,model,model},texture,replacement?texture:"",exists);
    return !source.Resource.empty() && exists(source.Resource)?source.Resource:std::string{};
}
WeaponDependencyPlan WeaponPresentationDependencies(const std::string& model,const ResourceReader& read,const ResourceExists& exists,const std::vector<ModelRedirect>& configured,size_t pathLimit)
{
    if(pathLimit<1 || pathLimit>128)throw std::runtime_error("invalid dependency path budget");
    std::set<std::string> files,visited,handModels;std::vector<std::string> queue;
    auto add=[&](const std::string& path,bool required=true,bool inspectModel=true)
    {
        if(!Safe(path,pathLimit))throw std::runtime_error("invalid weapon dependency: "+path);
        const auto physical=inspectModel && Lower(path).ends_with(".mdl")?ResolveModelSource(path,read,exists,configured).File:path;
        if(!exists(physical)){if(required)throw std::runtime_error("missing weapon dependency: "+path);return;}
        if(files.insert(path).second && inspectModel && Lower(path).ends_with(".mdl"))queue.push_back(path);
    };
    add(model);
    rapidjson::Document common;
    if(exists("materials/common.json")){const auto json=Text(read,"materials/common.json");common.Parse(json.data(),json.size());}
    while(!queue.empty())
    {
        const auto name=queue.back();queue.pop_back();if(!visited.insert(name).second)continue;
        constexpr std::string_view viewPrefix = "models/v_";
        const std::string_view modelPath(name);
        if (modelPath.starts_with("models/v_balrog") && modelPath.ends_with(".mdl"))
        {
            const auto stem = modelPath.substr(viewPrefix.size(), modelPath.size() - viewPrefix.size() - 4);
            if (const auto* card = FindBalrogHudCard(stem))
            {
                add(card->list);
                add(card->atlas);
                if (card->ammoAtlas) add(card->ammoAtlas);
                if (std::string_view(card->classname) == "weapon_balrog1") add(Balrog1AttachmentSprite);
            }
        }
        if(Lower(name)=="models/v_tknifeex2.mdl")for(const auto* file:TKnifeEx2Resources)add(file);
        if(Lower(name)=="models/v_k3.mdl")for(const auto* file:K3Resources)add(file);
        if(Lower(name)=="models/v_cannon.mdl")for(const auto* file:CannonResources)add(file);
        if(Lower(name)=="models/v_m249ex.mdl")for(const auto* file:M249EXResources)add(file);
        if(Lower(name)=="models/v_skull1.mdl")for(const auto* file:Skull1Resources)add(file);
        if(Lower(name)=="models/v_skull2.mdl")for(const auto* file:Skull2Resources)add(file);
        if(Lower(name)=="models/v_skull3.mdl")for(const auto* file:Skull3Resources)add(file);
        if(Lower(name)=="models/v_skull5.mdl")for(const auto* file:Skull5Resources)add(file);
        if(Lower(name)=="models/v_balrog11.mdl")for(const auto* file:Balrog11Resources)add(file);
        if(Lower(name)=="models/v_balrog3.mdl" || Lower(name)=="models/v_balrog3b.mdl")
            for(const auto* file:Balrog3Resources)add(file);
        if(Lower(name)=="models/v_dragonsword.mdl" || Lower(name)=="models/v_skullaxe.mdl")
        {
            const bool dragon=Lower(name)=="models/v_dragonsword.mdl";
            const auto& resources=melee::Resource(dragon?melee::Variant::DragonSword:melee::Variant::SkullAxe);
            add(resources.playerModel);add(resources.worldModel);
            for(const auto* file:dragon?DragonSwordHudResources:SkullAxeHudResources)add(file);
            if(dragon)
            {
                add("models/ef_dragonsword.mdl");
                for(const auto* sound:melee::DragonSwordSounds)add(std::string("sound/")+sound);
            }
            else for(const auto* sound:melee::SkullAxeSounds)add(std::string("sound/")+sound);
        }
        if(Lower(name)=="models/v_beamgun.mdl" || Lower(name)=="models/v_beamgunle.mdl")
        {
            const auto& resources=Lower(name)=="models/v_beamgunle.mdl"?BeamgunLEResources:BeamgunResources;
            for(const auto* file:resources)add(file);
            for(const auto* file:BeamgunSounds)add(file);
        }
        if(visited.size()>64 || files.size()>8192)throw std::runtime_error("weapon dependency budget exceeded");
        const auto source=ResolveModelSource(name,read,exists,configured);
        if(source.Redirected)add(ModelSourceDescriptor(name),false);
        const auto handConfig=name.substr(0,name.size()-4)+"_hands.json";
        if(exists(handConfig)) {
            add(handConfig);const auto text=Text(read,handConfig);
            if(text.size()>65536)throw std::runtime_error("hand profile exceeds size limit");
            rapidjson::Document hands;hands.Parse(text.data(),text.size());
            if(hands.HasParseError() || !hands.IsObject() || !hands.HasMember("version") || !hands["version"].IsInt() || hands["version"].GetInt()!=1)
                throw std::runtime_error("invalid hand profile version");
            std::string donor="models/csol/hands/v_hegrenade.mdl";
            if(hands.HasMember("donor")){if(!hands["donor"].IsString())throw std::runtime_error("invalid hand donor");donor=hands["donor"].GetString();}
            if(!donor.starts_with("models/csol/hands/") || !donor.ends_with(".mdl"))throw std::runtime_error("invalid hand donor path");
            add(donor);handModels.insert(donor);
        }
        auto bytes=read(source.File);DecodeStudioModel(bytes);
        if(Word(bytes,0)!=0x54534449 || Word(bytes,4)!=10)throw std::runtime_error("unsupported dependency model");
        const int length=Word(bytes,72);if(length<244 || size_t(length)>bytes.size())throw std::runtime_error("invalid dependency model length");bytes.resize(length);
        if(Word(bytes,184)==0){
            auto textureFile=StudioTextureModel(source.File);
            if(!exists(textureFile) && source.Redirected)textureFile=StudioTextureModel(source.PhysicalName);
            add(textureFile,true,false);
            auto textureBytes=read(textureFile);DecodeStudioModel(textureBytes);bytes=AppendStudioTextures(bytes,textureBytes);
        }
        std::vector<std::vector<std::byte>> sequenceData;
        for(const auto& file:SequenceFiles(source.File,exists)){add(file);sequenceData.push_back(read(file));}
        // Enumeration reads descriptors/events/textures, never bone samples.
        // Keep dependencies from every authored track, including tracks that
        // guarded runtime samplers cannot use with this model's skeleton.
        bytes=AppendSequences(bytes,sequenceData,SequenceReadPolicy::AllowUnsupportedTracks);
        const int textures=Word(bytes,180),textureAt=Word(bytes,184),sequences=Word(bytes,164),sequenceAt=Word(bytes,168);
        if(textures<0 || textures>4096 || sequences<1 || sequences>2048)throw std::runtime_error("invalid dependency table count");
        ModelJSON config;const auto json=name.substr(0,name.size()-4)+".json";
        if(exists(json)){add(json);config=ParseModelJSON(Text(read,json),textures,sequences);}
        const auto materialFile=ResolveModelMaterialSource(name,exists);
        rapidjson::Document localMaterials;
        const bool preparedMaterials=exists(materialFile);
        if(preparedMaterials)
        {
            add(materialFile);
            const auto text=Text(read,materialFile);localMaterials.Parse(text.data(),text.size());
            if(localMaterials.HasParseError() || !localMaterials.IsObject() ||
                !localMaterials.HasMember("Materials") || !localMaterials["Materials"].IsArray())
                throw std::runtime_error("invalid model materials: "+materialFile);
        }
        const auto& materials=preparedMaterials?localMaterials:common;
        for(const auto& sprite:config.Sprites)add(sprite.Sprite);
        for(int i=0;i<textures;++i)
        {
            const auto at=Record(bytes,textureAt,i,textures,80);const auto original=Name(bytes,at,64);std::string replacement;
            for(const auto& binding:config.Textures)if(binding.Texture==i)replacement=binding.Name;
            const auto textureSource=ResolveTextureSource(source,original,replacement,exists);
            const auto texture=textureSource.Name;
            for(const auto& probe:textureSource.Probes)add(probe);
            if(!textureSource.Resource.empty())add(textureSource.Resource,!textureSource.EmbeddedFallback);
            const auto key=Lower(name+"/"+texture);
            if(materials.IsObject() && materials.HasMember("Materials") && materials["Materials"].IsArray())for(const auto& row:materials["Materials"].GetArray())
            {
                if(!row.IsObject() || !row.HasMember("OriginalTexture") || !row["OriginalTexture"].IsString())continue;
                auto original=Lower(row["OriginalTexture"].GetString());std::replace(original.begin(),original.end(),'\\','/');if(original!=key)continue;
                if(!preparedMaterials)add("materials/common.json");
                for(const auto* field:{"BaseTexture","NormalTexture","SpecularTexture","EmissiveTexture","DispTexture"})
                    if(row.HasMember(field) && row[field].IsString() && row[field].GetStringLength() && std::string_view(row[field].GetString())!="OriginalTexture")add(row[field].GetString());
            }
            if(!textureSource.Descriptor.empty())
            {
                const auto& descriptor=textureSource.Descriptor;
                const auto file="shader/"+descriptor+".txt";add(file);add("shader/env.txt");
                std::istringstream parameters(Text(read,file));std::string key;float value;int p,index=0;
                parameters>>key>>value;while(parameters>>p>>key>>value)if(p==0)index=int(value);
                std::istringstream mapping(Text(read,"shader/env.txt"));std::string line;
                while(std::getline(mapping,line)){std::istringstream row(line);int n;std::string base,extra;if((row>>n>>base) && !(row>>extra) && n==index)for(const auto* face:{"rt","bk","lf","ft","up","dn"})add("gfx/env/"+base+face+".tga");}
            }
            auto handTexture=texture;if(handTexture.starts_with('#') && handTexture.size()>7)handTexture.erase(0,7);
            constexpr const char* hands[]{"cso_highq_hand__long_512.bmp","cso_highq_hand_512.bmp","cso_girl_hand_long.bmp","cso_girl_hand.bmp","hand.bmp"};
            constexpr const char* suffix[]{"MaleLong.tga","MaleShort.tga","FemaleLong.tga","FemaleShort.tga","MaleOrg.tga"};
            for(int h=0;h<5;++h)if(Lower(handTexture)==hands[h]){add("gfx/tattoo/"+std::string(suffix[h]));add("gfx/tattoo/tattoo.cso",false);}
        }
        for(int i=0;i<sequences;++i)
        {
            const auto at=Record(bytes,sequenceAt,i,sequences,176);const int count=Word(bytes,at+48),events=Word(bytes,at+52);
            for(int e=0;e<count;++e)
            {
                const auto event=Record(bytes,events,e,count,76);const auto options=Name(bytes,event+12,64);const int id=Word(bytes,event+4);
                if(id>=5000 && id<=5639 && options.starts_with('#'))
                {
                    if (const auto rule = ParseSpriteEvent(id, options))
                    {
                        add(StudioFlashResource(name, rule->Resource));
                        if (rule->Alternate) add(StudioFlashResource(name, rule->Alternate));
                    }
                }
                else if(id==5008)
                {
                    // Original client 02A419D6..02A41A97: numeric world
                    // footsteps have no literal WAV in the model. strtol
                    // preserves atoi's empty/prefix parsing without signed
                    // conversion overflow; only results 0..4 select sounds.
                    switch(std::strtol(options.c_str(),nullptr,10))
                    {
                    case 0:case 3:
                        add("sound/zombi/boss_footstep_1.wav");
                        add("sound/zombi/boss_footstep_2.wav");break;
                    case 1:add("sound/zombi/oberon/knife_walk1.wav");break;
                    case 2:add("sound/zombi/oberon/knife_walk2.wav");break;
                    case 4:add("sound/zombi/boss_footstep_1.wav");break;
                    }
                }
                // CSO event5005 consumes three parameter bytes before its
                // sample name. Event5004 and ordinary sound events do not.
                else if(Lower(options).ends_with(".wav"))
                {
                    if(SkipStudioSound(name,id,options))continue;
                    if(id==5005 && options.size()<=3)throw std::runtime_error("invalid event5005 sound");
                    const auto local=guest::cof::resources::StudioLocalSoundDependency(name,id,options);
                    if(local.kind==guest::cof::StudioSoundKind::OriginalMissing)continue;
                    if(local.kind==guest::cof::StudioSoundKind::LocalResource)
                        add(std::string(local.resource));
                    else
                    {
                        // 5005's first three bytes are parameters. The original
                        // 31500 model uses Windows separators in the sample.
                        auto sample=options.substr(id==5005?3:0);
                        std::replace(sample.begin(),sample.end(),'\\','/');
                        if(sample.starts_with('/') || sample.starts_with("./") ||
                           sample.find("//")!=sample.npos || sample.find("/./")!=sample.npos)
                            throw std::runtime_error("invalid studio sound path: "+sample);
                        add("sound/"+sample); // full path safety, length and existence checks
                    }
                }
            }
        }
        for(int slot=0;slot<2;++slot)
        {
            const auto definition=PartsProfile(name,slot);if(definition.Actions.empty())continue;
            std::string part=name.substr(0,name.size()-4)+"_parts";if(definition.Behavior!=PartsBehavior::Standard)part+=slot==0?"01":"02";add(part+".mdl");
        }
        if(name=="models/v_revivegun.mdl")for(const auto* action:{"idle","draw"})for(const auto* variant:{"1","2"})for(const auto* hand:{"","_left"})add("sprites/ef_revivegun_"+std::string(action)+variant+hand+".spr");
    }
    return {{files.begin(),files.end()},{handModels.begin(),handModels.end()}};
}
std::vector<std::string> WeaponDependencies(const std::string& model,const ResourceReader& read,const ResourceExists& exists,const std::vector<ModelRedirect>& configured,size_t pathLimit)
{
    return WeaponPresentationDependencies(model,read,exists,configured,pathLimit).files;
}
}
