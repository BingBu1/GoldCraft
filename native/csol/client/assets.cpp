// SPDX-License-Identifier: GPL-3.0-or-later
#include "source_mesh.hpp"
#include "assets.hpp"
#include "scenario/monsters/cut_mesh.hpp"
#include "../scenario/custom/body_stains.hpp"
#include "scenario/core/enchant_glint.hpp"
#include "../model_codec.hpp"
#include "../parts.hpp"
#include "../dependencies.hpp"
#include "../hand_adapter.hpp"
#include "../texture_model.hpp"
#include "../material_source.hpp"
#include "characters.hpp"
#include <event_api.h>
#include <rapidjson/document.h>
#include <algorithm>
#include <cmath>
#include <sstream>
#include <unordered_set>

namespace csol::client
{
namespace
{
std::unordered_map<std::string,std::unique_ptr<Asset>> assets;
std::unordered_map<const model_t*,Asset*> modelAssets;
struct CachedImage
{
    GLuint texture{};
    int width{},height{};
    std::vector<GLuint> frames;
    void Release() const
    {
        glDeleteTextures(1,&texture);
        if (!frames.empty()) glDeleteTextures(GLsizei(frames.size()),frames.data());
    }
};
std::unordered_map<std::string,CachedImage> images;
struct Environment { GLuint texture{}; float add{}; };
std::unordered_map<std::string,Environment> environments;
rapidjson::Document common;
bool commonLoaded{};
std::string Lower(std::string text) { for(auto& c:text)c=char(std::tolower((unsigned char)c));return text; }
std::string Text(const char* name) { const auto bytes=ReadResource(name);return {(const char*)bytes.data(),bytes.size()}; }
std::string Directory(const std::string& name) { return name.substr(0,name.find_last_of("/\\")+1); }
bool SafePath(std::string_view path) { return !path.empty() && path.front()!='/' && path.front()!='\\' && path.find(':')==path.npos && path.find("..") == path.npos; }

GLuint LoadImage(const std::string& path, int& width, int& height)
{
    if(!SafePath(path))throw std::runtime_error("invalid texture path");
    if(auto it=images.find(path);it!=images.end()){width=it->second.width;height=it->second.height;return it->second.texture;}
    const auto bytes=ReadResource(path.c_str());
    auto image=Lower(path).ends_with(".tga")?DecodeTGA(bytes):DecodeBMP(bytes);
    width=image.Width;height=image.Height;
    const auto id=UploadImage(image);images.emplace(path,CachedImage{id,width,height});return id;
}
void UploadEnvironment(const std::string& selected, Environment& result)
{
    constexpr const char* suffix[]{"rt","bk","lf","ft","up","dn"};
    constexpr GLenum targets[]{GL_TEXTURE_CUBE_MAP_POSITIVE_X,GL_TEXTURE_CUBE_MAP_POSITIVE_Y,GL_TEXTURE_CUBE_MAP_NEGATIVE_X,GL_TEXTURE_CUBE_MAP_NEGATIVE_Y,GL_TEXTURE_CUBE_MAP_POSITIVE_Z,GL_TEXTURE_CUBE_MAP_NEGATIVE_Z};
    std::array<Image,6> faces;
    for(int f=0;f<6;++f)
    {
        const auto image=DecodeTGA(ReadResource(("gfx/env/"+selected+suffix[f]+".tga").c_str()));
        if(image.Width!=image.Height || image.Width<128 || image.Width%128)throw std::runtime_error("invalid cubemap size");
        faces[f]={128,128,std::vector<uint8_t>(128*128*4)};const unsigned step=image.Width/128;
        for(int y=0;y<128;++y)for(int x=0;x<128;++x)
        {
            int dx=y,dy=x;if(f==1){dx=x;dy=127-y;}else if(f==2){dx=127-y;dy=127-x;}else if(f==3){dx=127-x;dy=y;}
            memcpy(faces[f].RGBA.data()+(dy*128+dx)*4,image.RGBA.data()+(y*step*image.Width+x*step)*4,4);
        }
    }
    glGenTextures(1,&result.texture);glBindTexture(GL_TEXTURE_CUBE_MAP,result.texture);
    for(int f=0;f<6;++f)glTexImage2D(targets[f],0,GL_RGBA8,128,128,0,GL_RGBA,GL_UNSIGNED_BYTE,faces[f].RGBA.data());
    glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_CUBE_MAP,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    for(auto p:{GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T,GL_TEXTURE_WRAP_R})glTexParameteri(GL_TEXTURE_CUBE_MAP,p,GL_CLAMP_TO_EDGE);
}

GLuint SourceEnvironment()
{
    const char* level = engine.pfnGetLevelName();
    if (!level || !SafePath(level)) return 0;
    const auto key = std::string("source/") + level;
    auto [entry, inserted] = environments.try_emplace(key);
    if (!inserted) return entry->second.texture;
    try
    {
        // Legacy BSPs have a worldspawn sky instead of Source reflection probes.
        auto* world = engine.GetEntityByIndex(0);
        std::vector<std::byte> file;
        std::string_view entities;
        if (world && world->model && world->model->entities)
            entities = world->model->entities;
        else
        {
            file = ReadResource(level);
            source_mesh::Reader bsp{file};
            const auto offset = bsp.Field(4), length = bsp.Field(8);
            const auto bytes = bsp.At(offset).Take(length);
            entities = {reinterpret_cast<const char*>(bytes.data()), bytes.size()};
        }
        const auto worldspawn = entities.substr(0, entities.find('}'));
        const auto keyAt = worldspawn.find("\"skyname\"");
        if (keyAt == worldspawn.npos) return 0;
        const auto first = worldspawn.find('"', keyAt+9);
        if (first == worldspawn.npos) return 0;
        const auto sky = worldspawn.substr(first+1, worldspawn.find('"', first+1)-first-1);
        if (sky.size() > 64 || !SafePath(sky)) return 0;
        UploadEnvironment(std::string(sky), entry->second);
        engine.Con_DPrintf("CSOLSupport: Source reflection %s %.*s\n",level,int(sky.size()),sky.data());
    }
    catch (const std::exception& e)
    {
        engine.Con_DPrintf("CSOLSupport: Source sky unavailable: %s\n", e.what());
    }
    return entry->second.texture;
}

Environment LoadEnvironment(std::string_view name)
{
    const int at=name.starts_with('@')?0:name.size()>=7 && name[3]=='@'?3:-1;
    if(at<0 || name.size()<at+4)return {};
    std::string descriptor(name.substr(at,4));if(descriptor=="@00a")descriptor="@000";
    if(!SafePath(descriptor))throw std::runtime_error("invalid environment path");
    if(auto it=environments.find(descriptor);it!=environments.end())return it->second;
    std::istringstream input(Text(("shader/"+descriptor+".txt").c_str()));
    Environment result;std::string key;float value{};int parameter{},index{};
    if(!(input>>key>>value) || key!="type" || value!=0)throw std::runtime_error("unsupported environment type");
    while(input>>parameter>>key>>value)
    {
        if(!std::isfinite(value) || std::abs(value)>1024 || parameter<0 || parameter>2)throw std::runtime_error("invalid environment parameter");
        if(parameter==0){if(value<0 || value!=std::floor(value))throw std::runtime_error("invalid environment index");index=int(value);}
        if(parameter==2)result.add=value;
    }
    std::istringstream mapping(Text("shader/env.txt"));std::string line,selected;
    while(std::getline(mapping,line)){std::istringstream row(line);int number{};std::string file,extra;if((row>>number>>file) && !(row>>extra) && number==index)selected=file;}
    if(!SafePath(selected))throw std::runtime_error("missing environment mapping");
    UploadEnvironment(selected, result);
    environments.emplace(descriptor,result);return result;
}

void CommonMaterials(Asset& asset,const std::vector<std::string>& names)
{
    const auto materialFile=ResolveModelMaterialSource(asset.name,
        [](const std::string& path){return Exists(path.c_str());});
    const bool preparedMaterials=Exists(materialFile.c_str());
    rapidjson::Document localMaterials;
    if(preparedMaterials){
        const auto text=Text(materialFile.c_str());localMaterials.Parse(text.data(),text.size());
        if(localMaterials.HasParseError() || !localMaterials.IsObject() ||
            !localMaterials.HasMember("Materials") || !localMaterials["Materials"].IsArray())
            throw std::runtime_error("invalid model materials: "+materialFile);
    }
    if(!preparedMaterials && !commonLoaded){
        commonLoaded=true;common.SetObject();common.AddMember("Materials",rapidjson::Value(rapidjson::kArrayType),common.GetAllocator());
        for(const auto* path:{"materials/common.json","materials/csol/characters.json"})if(Exists(path)){
            const auto text=Text(path);rapidjson::Document document;document.Parse(text.data(),text.size());
            if(document.HasParseError() || !document.IsObject() || !document.HasMember("Materials") || !document["Materials"].IsArray())throw std::runtime_error("invalid common materials");
            for(const auto& row:document["Materials"].GetArray()){rapidjson::Value copy;copy.CopyFrom(row,common.GetAllocator());common["Materials"].PushBack(copy,common.GetAllocator());}
        }
    }
    const auto& materials=preparedMaterials?localMaterials:common;
    if(materials.IsNull())return;
    if(materials.HasParseError() || !materials.IsObject() || !materials.HasMember("Materials") || !materials["Materials"].IsArray())throw std::runtime_error("invalid common materials");
    const auto prefix=Lower(asset.name)+"/";
    for(const auto& row:materials["Materials"].GetArray())
    {
        if(!row.IsObject() || !row.HasMember("OriginalTexture") || !row["OriginalTexture"].IsString())continue;
        if(row.HasMember("SubKey") && (!row["SubKey"].IsInt() || row["SubKey"].GetInt()))continue;
        auto key=Lower(row["OriginalTexture"].GetString());std::replace(key.begin(),key.end(),'\\','/');
        if(!key.starts_with(prefix))continue;
        for(size_t i=0;i<names.size();++i)if(key==prefix+Lower(names[i]))
        {
            auto& m=asset.materials[i];asset.special=true;
            if((preparedMaterials || asset.name.starts_with("models/player/csol")) && row.HasMember("BaseTexture") && row["BaseTexture"].IsString()){
                const std::string path=row["BaseTexture"].GetString();
                if(!path.empty() && path!="OriginalTexture"){
                    if(!Exists(path.c_str()))throw std::runtime_error("missing material base texture: "+path);
                    m.texture=LoadImage(path,m.width,m.height);m.externalTexture=true;
                }
            }
            if(row.HasMember("BlendMode") && row["BlendMode"].IsString())
            {const std::string_view mode=row["BlendMode"].GetString();m.commonAlpha=mode=="Translucent";m.commonAdd=mode=="Additive";}
            if(row.HasMember("BaseColor"))
            {
                const auto& color=row["BaseColor"];if(!color.IsArray() || color.Size()!=4)throw std::runtime_error("invalid material color");
                for(unsigned c=0;c<4;++c)if(!color[c].IsNumber() || !std::isfinite(color[c].GetDouble()))throw std::runtime_error("invalid material color value");
                m.commonOpacity=float(color[3].GetDouble());
                for(unsigned c=0;c<3;++c)m.commonColor[c]=float(color[c].GetDouble());
            }
        }
    }
}
int HandType(std::string_view name)
{
    if(name.size()>=7 && name.front()=='#')name.remove_prefix(7);
    constexpr const char* names[]{"cso_highq_hand__long_512.bmp","cso_highq_hand_512.bmp","cso_girl_hand_long.bmp","cso_girl_hand.bmp","hand.bmp"};
    for(int i=0;i<5;++i)if(Lower(std::string(name))==names[i])return i;return -1;
}
GLuint EmbeddedTexture(Asset& asset, int i, const mstudiotexture_t& src)
{
    const auto key=asset.name+"#"+std::to_string(i);
    if(auto it=images.find(key);it!=images.end())return it->second.texture;
    const auto pixels=size_t(src.width)*src.height;
    const auto embedded=asset.Data<uint8_t>(src.index,int(pixels)+768);
    const auto* palette=embedded.data()+pixels;
    Image image{unsigned(src.width),unsigned(src.height),std::vector<uint8_t>(pixels*4)};
    for(size_t p=0;p<pixels;++p){
        const auto index=embedded[p];memcpy(image.RGBA.data()+p*4,palette+index*3,3);
        image.RGBA[p*4+3]=(src.flags&0x40) && index==255?0:255;
    }
    const auto id=UploadImage(image);
    images.emplace(key,CachedImage{id,src.width,src.height});
    return id;
}
void Materials(Asset& asset)
{
    const auto& h=asset.Header();auto textures=asset.Data<mstudiotexture_t>(h.textureindex,h.numtextures);
    auto json=asset.name.substr(0,asset.name.size()-4)+".json";
    if(Exists(json.c_str())){asset.config=ParseModelJSON(Text(json.c_str()),h.numtextures,h.numseq);asset.special=true;}
    std::vector<std::string> names;
    for(int i=0;i<h.numtextures;++i)
    {
        const auto& src=textures[i];Material m;m.width=src.width;m.height=src.height;m.flags=src.flags;
        if(src.width<1 || src.height<1 || src.width>4096 || src.height>4096)throw std::runtime_error("invalid model texture size");
        const auto original=Name(src.name);std::string replacement;
        for(const auto& bind:asset.config.Textures)if(bind.Texture==i)replacement=bind.Name;
        const auto source=ResolveTextureSource(asset.source,original,replacement,[](const std::string& file){return Exists(file.c_str());});
        const auto& name=source.Name;
        names.push_back(name);
        static_cast<MaterialPolicy&>(m)=source.Policy;asset.special|=m.special;
        bool dimensions=false;
        if(name.size()>7 && name[0]=='#' && std::all_of(name.begin()+1,name.begin()+7,[](char c){return c>='0'&&c<='9';}))
        {
            const int w=atoi(name.substr(1,3).c_str()),height=atoi(name.substr(4,3).c_str());
            if(w && height){m.width=w;m.height=height;dimensions=true;asset.special=true;}
        }
        m.originalHeight=m.height;m.hand=HandType(name);
        m.stainArm=scenario::custom::BodyStainArmMaterial(original);
        if(!m.stainArm && m.hand>=0)m.stainArm=scenario::custom::BodyStainArmMaterial(name);
        // CSO's ordinary guns also use the full 256x256 MaleOrg atlas. Keep
        // stock unprefixed hand.bmp out of this mapping (different UV layout).
        if(m.hand==4 && m.originalHeight!=252 && !(dimensions && m.width==256 && m.height==256))m.hand=-1;
        m.enchantArm=m.hand>=0 || m.stainArm || glint::Arm(asset.name,original) || glint::Arm(asset.name,name);
        m.enchantEffect=glint::Effect(original) || glint::Effect(name);
        asset.special|=m.hand>=0;
        const auto& path=source.Resource;
        if(!path.empty() && Exists(path.c_str())){
            m.texture=LoadImage(path,m.width,m.height);m.externalTexture=true;
        }else{
            // The engine already owns embedded player textures. Validate the
            // range now and upload a second copy only if custom geometry uses it.
            if(asset.nativePlayer)asset.Data<uint8_t>(src.index,src.width*src.height+768);
            else m.texture=EmbeddedTexture(asset,i,src);
            if(source.External && !source.EmbeddedFallback)engine.Con_Printf("CSOLSupport: missing external texture %s/%s\n",asset.name.c_str(),name.c_str());}
        const auto env=LoadEnvironment(source.Descriptor);m.environment=env.texture;m.environmentAdd=env.add;asset.special|=env.texture!=0;
        asset.materials.push_back(m);
    }
    CommonMaterials(asset,names);
    for(const auto& binding:asset.config.Sprites){asset.materials[binding.Texture].sprite=int(asset.sprites.size());asset.sprites.push_back(LoadEngineModel(binding.Sprite.c_str()));}
    for(size_t i=0;i<asset.config.Fades.size();++i)asset.materials[asset.config.Fades[i].Texture].fade=int(i);
    if(!asset.nativePlayer)return;
    for(int i=0;i<h.numtextures;++i){
        const auto& m=asset.materials[i];
        // Renderer represents $0b with its double-sided, fullbright additive pass.
        if(m.environment || m.fade>=0 || m.commonAlpha || m.commonAdd ||
            (m.special && (m.blend!=Blend::Add || m.cull || m.depth))){
            asset.nativePlayer=false;asset.playerSkinOverrides.clear();return;
        }
        if(m.externalTexture || m.sprite>=0 || m.special || m.width!=textures[i].width || m.height!=textures[i].height)
            asset.playerSkinOverrides.push_back(i);
    }
}
void Geometry(Asset& asset)
{
    const auto& h=asset.Header();
    const auto textures=asset.Data<mstudiotexture_t>(h.textureindex,h.numtextures);
    for(int i=0;i<h.numtextures;++i)if(!asset.materials[i].texture)
        asset.materials[i].texture=EmbeddedTexture(asset,i,textures[i]);
    source_mesh::Mesh imported;
    if (!asset.sourceMesh.empty())
    {
        imported.Parse(asset.sourceMesh, asset);
        for (const auto& surface : imported.surfaces)
        {
            using Map = source_mesh::Surface::Map;
            const auto key = asset.name + (surface.normalMap ? "#normal/" : "#source/") +
                std::to_string(surface.texture) + "/" + std::to_string(int(surface.map));
            auto& image = images[key];
            if (!image.texture)
            {
                glGenTextures(1, &image.texture);
                glBindTexture(GL_TEXTURE_2D, image.texture);
                try { surface.Upload(image.frames); }
                catch (...)
                {
                    image.Release();
                    images.erase(key);
                    throw;
                }
                engine.Con_Printf("CSOLSupport: Source texture %u x %u VTF=%d\n",
                    surface.width, surface.height, int(surface.compressed));
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                if (GLEW_EXT_texture_filter_anisotropic)
                {
                    GLfloat maximum{};
                    glGetFloatv(GL_MAX_TEXTURE_MAX_ANISOTROPY_EXT, &maximum);
                    glTexParameterf(GL_TEXTURE_2D, GL_TEXTURE_MAX_ANISOTROPY_EXT, std::min(8.f, maximum));
                }
                if (surface.map == Map::LightWarp)
                {
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                }
                image.width = surface.width;
                image.height = surface.height;
            }
            auto& m = asset.materials[surface.texture];
            if (surface.map == Map::Exponent)
            {
                m.exponentMap = image.texture;
                continue;
            }
            if (surface.map == Map::LightWarp)
            {
                m.lightWarp = image.texture;
                continue;
            }
            if (surface.normalMap)
            {
                m.normalMap = image.texture;
                continue;
            }
            if ((m.sourceFlags & 128) && (m.sourceLight[12] || m.sourceLight[13] || m.sourceLight[14]))
                m.environment = SourceEnvironment();
            m.sourceFrames = image.frames;
            m.texture = image.frames.empty() ? image.texture : image.frames.front();
            m.width = image.width;
            m.height = image.height;
            m.externalTexture = true;
        }
        asset.batches = std::move(imported.batches);
        engine.Con_Printf("CSOLSupport: Source mesh %s, %u vertices, %u triangles\n",
            asset.name.c_str(), unsigned(imported.vertices.size()), unsigned(imported.indices.size()/3));
    }
    auto& vertices = imported.vertices;
    auto& indices = imported.indices;
    auto groups=asset.Data<mstudiobodyparts_t>(h.bodypartindex,h.numbodyparts);
    for(int g=0;g<h.numbodyparts;++g)
    {
        if (asset.sourceView || (!asset.sourceMesh.empty() && (g == imported.group || g >= imported.originalGroups))) continue;
        const auto& group=groups[g];if(group.base<1 || group.nummodels<1)throw std::runtime_error("invalid bodygroup");
        auto models=asset.Data<mstudiomodel_t>(group.modelindex,group.nummodels);
        for(int s=0;s<group.nummodels;++s)
        {
            const auto& model=models[s];auto positions=asset.Data<std::array<float,3>>(model.vertindex,model.numverts);
            auto normals=asset.Data<std::array<float,3>>(model.normindex,model.numnorms);
            auto bones=asset.Data<uint8_t>(model.vertinfoindex,model.numverts);auto normalBones=asset.Data<uint8_t>(model.norminfoindex,model.numnorms);
            for(const auto& mesh:asset.Data<mstudiomesh_t>(model.meshindex,model.nummesh))
            {
                if(mesh.skinref<0 || mesh.skinref>=h.numskinref)throw std::runtime_error("invalid mesh skin reference");
                Batch batch{unsigned(indices.size()),0,g,s,mesh.skinref};int cursor=mesh.triindex;
                for(;;)
                {
                    const int command=asset.Data<int16_t>(cursor)[0];cursor+=2;if(!command)break;
                    const int count=std::abs(command);if(count<3)throw std::runtime_error("invalid studio triangle command");
                    auto stream=asset.Data<int16_t>(cursor,count*4);cursor+=count*8;const auto first=uint32_t(vertices.size());
                    if(vertices.size()+count>2*1024*1024)throw std::runtime_error("studio mesh exceeds vertex budget");
                    for(int v=0;v<count;++v)
                    {
                        const int p=stream[v*4],n=stream[v*4+1];if(p<0 || p>=positions.size() || n<0 || n>=normals.size() || bones[p]>=h.numbones || normalBones[n]>=h.numbones)throw std::runtime_error("invalid studio vertex index");
                        Vertex vert{};memcpy(vert.position,positions[p].data(),12);memcpy(vert.normal,normals[n].data(),12);vert.uv[0]=stream[v*4+2];vert.uv[1]=stream[v*4+3];vert.bone=bones[p];vert.normalBone=normalBones[n];vertices.push_back(vert);
                        if(v>=2){indices.push_back(command<0?first:first+v-2);indices.push_back(first+(command>0 && (v&1)?v:v-1));indices.push_back(first+(command>0 && (v&1)?v-1:v));}
                    }
                }
                batch.count=unsigned(indices.size())-batch.offset;asset.batches.push_back(batch);
            }
        }
    }
    sever::Prepare(asset, vertices, indices);
    glGenVertexArrays(1,&asset.vao);glGenBuffers(1,&asset.vbo);glGenBuffers(1,&asset.ibo);glBindVertexArray(asset.vao);
    glBindBuffer(GL_ARRAY_BUFFER,asset.vbo);glBufferData(GL_ARRAY_BUFFER,vertices.size()*sizeof(Vertex),vertices.data(),GL_STATIC_DRAW);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,asset.ibo);glBufferData(GL_ELEMENT_ARRAY_BUFFER,indices.size()*4,indices.data(),GL_STATIC_DRAW);
    for(int i=0;i<3;++i){glEnableVertexAttribArray(i);glVertexAttribPointer(i,i==2?2:3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)(size_t(i)*12));}
    glEnableVertexAttribArray(3);glVertexAttribIPointer(3,2,GL_INT,sizeof(Vertex),(void*)offsetof(Vertex,bone));
    if (!imported.blend.empty())
    {
        using namespace source_mesh;
        imported.blend.resize(vertices.size());
        glGenBuffers(1, &asset.blendVbo);
        glBindBuffer(GL_ARRAY_BUFFER, asset.blendVbo);
        glBufferData(GL_ARRAY_BUFFER, imported.blend.size()*sizeof(BlendVertex), imported.blend.data(), GL_STATIC_DRAW);
        for (unsigned i = 0; i < 6; ++i)
        {
            glEnableVertexAttribArray(4+i);
            glVertexAttribPointer(4+i, 4, GL_FLOAT, GL_FALSE, sizeof(BlendVertex),
                reinterpret_cast<void*>(size_t(i)*4*sizeof(float)));
        }
    }
}
}

GLuint UploadImage(const Image& image)
{
    GLuint id{};glGenTextures(1,&id);glBindTexture(GL_TEXTURE_2D,id);
    glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,image.Width,image.Height,0,GL_RGBA,GL_UNSIGNED_BYTE,image.RGBA.data());
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);return id;
}
Asset::~Asset(){if(blendVbo)glDeleteBuffers(1,&blendVbo);if(vao)glDeleteVertexArrays(1,&vao);if(vbo)glDeleteBuffers(1,&vbo);if(ibo)glDeleteBuffers(1,&ibo);}
std::pair<bool,Asset*> CachedAsset(model_t* model)
{
    if(!model)return {true,nullptr};
    const auto found=modelAssets.find(model);
    return found!=modelAssets.end()?std::pair{true,found->second}:std::pair<bool,Asset*>{false,nullptr};
}
Asset* GetAsset(model_t* model)
{
    if(!model)return nullptr;std::string name=model->name;
    if(auto found=assets.find(name);found!=assets.end()){auto* result=found->second.get();modelAssets[model]=result;return result;}
    auto asset=std::make_unique<Asset>();asset->name=name;
    asset->source=ResolveModelSource(name,[](const std::string& file){return ReadResource(file.c_str());},[](const std::string& file){return Exists(file.c_str());});
    asset->bytes=ReadResource(asset->source.File.c_str());
    const bool decoded=DecodeStudioModel(asset->bytes);
    asset->special=decoded || asset->source.Redirected;
    asset->nativePlayer=!decoded && name.starts_with("models/player/csol") && asset->source.File==name &&
        asset->Header().textureindex>0 && asset->Header().numtextures<=MAXSTUDIOSKINS;
    if(asset->Header().textureindex==0){
        auto textureFile=StudioTextureModel(asset->source.File);
        // Prepared aliases store the main bytes at the requested name while
        // the source descriptor retains the physical companion's location.
        if(!Exists(textureFile.c_str()) && asset->source.Redirected)
            textureFile=StudioTextureModel(asset->source.PhysicalName);
        if(Exists(textureFile.c_str())){
            auto textureBytes=ReadResource(textureFile.c_str());asset->special|=DecodeStudioModel(textureBytes);
            asset->bytes=AppendStudioTextures(asset->bytes,textureBytes);
        }
    }
    const auto& h=asset->Header();
    if(h.id!=0x54534449 || h.version!=10 || h.length<sizeof(studiohdr_t) || h.length>asset->bytes.size() || h.numbones<1 || h.numbones>MAXSTUDIOBONES || h.numtextures<0 || h.numtextures>4096 || h.numseq<1 || h.numseq>2048 || h.numbodyparts<0 || h.numbodyparts>256 || h.numattachments<0 || h.numattachments>64)throw std::runtime_error("unsupported studio layout");
    // A missing companion or a genuinely textureless stock model stays with
    // the host; the hand adapter never removes geometry without materials.
    if(!asset->special && (!h.numtextures || !h.textureindex)){assets.emplace(name,nullptr);modelAssets[model]=nullptr;return nullptr;}
    if(!h.textureindex)throw std::runtime_error("missing texture model companion");
    if(h.numskinref<1 || h.numskinref>4096 || h.numskinfamilies<1 || h.numskinfamilies>4096 || !h.numtextures)throw std::runtime_error("invalid skin dimensions");
    const auto extra = std::span<const std::byte>(asset->bytes).subspan(h.length);
    if (source_mesh::Tagged(extra))
    {
        asset->sourceMesh.assign(extra.begin(), extra.end());
        asset->special = true;
        asset->nativePlayer = false;
    }
    asset->bytes.resize(h.length);
    asset->Data<mstudiobone_t>(h.boneindex,h.numbones);asset->Data<mstudioattachment_t>(h.attachmentindex,h.numattachments);
    const auto skin=asset->Data<int16_t>(h.skinindex,h.numskinref*h.numskinfamilies);for(auto i:skin)if(i<0 || i>=h.numtextures)throw std::runtime_error("invalid skin table");
    const auto sequences=asset->Data<mstudioseqdesc_t>(h.seqindex,h.numseq);
    for(const auto& seq:sequences)for(const auto& event:asset->Data<mstudioevent_t>(seq.eventindex,seq.numevents))asset->spriteEvents|=event.options[0]=='#';
    asset->special|=asset->spriteEvents;
    asset->profile=FindBodyEffects(name);asset->special|=asset->profile!=BodyEffectProfile::None || !PartsProfile(name).Actions.empty();
    asset->revive=h.numseq==13 && h.numattachments>5 && Name(asset->Data<mstudiobone_t>(h.boneindex)[0].name)=="revivegun_root";
    asset->special|=asset->revive;
    asset->nativePlayer&=!asset->revive && asset->profile==BodyEffectProfile::None && PartsProfile(name).Actions.empty();
    Materials(*asset);FindHandModels(*asset);
    if((asset->special || sever::Candidate(name)) && !asset->nativePlayer)Geometry(*asset);
    auto* result=asset.get();assets.emplace(name,std::move(asset));modelAssets[model]=result;return result;
}
Asset* ViewHandAsset(Asset* original)
{
    if(!original || !ViewCharacter())return original;
    if(original->handAdaptationChecked)return original->adaptedHands?original->adaptedHands.get():original;
    original->handAdaptationChecked=true;
    // Existing CSO hand geometry is already selected by the character system.
    if(std::any_of(original->materials.begin(),original->materials.end(),[](const Material& m){return m.hand>=0;}))return original;
    std::string donor="models/csol/hands/v_hegrenade.mdl";
    HandAdapterOptions options;
    try {
        const std::string config=original->name.substr(0,original->name.size()-4)+"_hands.json";
        if(Exists(config.c_str())) {
            const auto text=Text(config.c_str());if(text.size()>65536)throw std::runtime_error("hand profile exceeds size limit");
            rapidjson::Document doc;doc.Parse(text.data(),text.size());
            if(doc.HasParseError() || !doc.IsObject() || !doc.HasMember("version") || !doc["version"].IsInt() || doc["version"].GetInt()!=1)throw std::runtime_error("invalid hand profile version");
            if(doc.HasMember("donor")) {
                if(!doc["donor"].IsString())throw std::runtime_error("invalid hand donor");
                donor=doc["donor"].GetString();
                if(!SafePath(donor) || !donor.starts_with("models/csol/hands/") || !donor.ends_with(".mdl"))throw std::runtime_error("invalid hand donor path");
            }
            if(doc.HasMember("textures")) {
                const auto& rows=doc["textures"];if(!rows.IsArray() || rows.Size()>128)throw std::runtime_error("invalid hand texture selection");
                for(const auto& row:rows.GetArray()){if(!row.IsString())throw std::runtime_error("invalid hand texture name");options.textures.push_back(Lower(row.GetString()));}
            }
            if(doc.HasMember("bones")) {
                const auto& rows=doc["bones"];if(!rows.IsArray() || rows.Size()>128)throw std::runtime_error("invalid hand bone mapping");
                for(const auto& row:rows.GetArray()) {
                    if(!row.IsObject() || !row.HasMember("donor") || !row["donor"].IsString() || !row.HasMember("target") || !row["target"].IsString())throw std::runtime_error("invalid hand bone names");
                    HandBoneBinding bone;bone.donor=Lower(row["donor"].GetString());bone.target=Lower(row["target"].GetString());
                    if(row.HasMember("transform")) {
                        const auto& matrix=row["transform"];if(!matrix.IsArray() || matrix.Size()!=12)throw std::runtime_error("invalid hand bone matrix");
                        for(unsigned i=0;i<12;++i){if(!matrix[i].IsNumber())throw std::runtime_error("invalid hand bone coefficient");bone.transform[i]=float(matrix[i].GetDouble());}
                    }
                    options.bones.push_back(std::move(bone));
                }
            }
        }
        // These shared templates are downloaded/pre-cached by the role pack.
        // Never discover donor resources from an unrelated local installation.
        if(!engine.pEventAPI || !engine.pEventAPI->EV_FindModelIndex || engine.pEventAPI->EV_FindModelIndex(donor.c_str())<=0)return original;
        auto bytes=ReadResource(donor.c_str());DecodeStudioModel(bytes);
        if(Range<studiohdr_t>(bytes,0)[0].textureindex==0) {
            auto textures=ReadResource(StudioTextureModel(donor).c_str());DecodeStudioModel(textures);
            bytes=AppendStudioTextures(bytes,textures);
        }
        auto merged=AdaptViewmodelHands(original->bytes,bytes,options);
        if(merged.bytes.empty()) {
            engine.Con_Printf("CSOLSupport: hands %s: %s\n",original->name.c_str(),merged.reason.c_str());return original;
        }
        if(!merged.bodygroups.empty() && original->profile!=BodyEffectProfile::None) {
            engine.Con_Printf("CSOLSupport: hands %s: conditional arms with body effects require asset preparation\n",original->name.c_str());return original;
        }
        auto adapted=std::make_unique<Asset>();adapted->name=original->name;adapted->source=original->source;
        adapted->bytes=std::move(merged.bytes);adapted->special=true;adapted->profile=original->profile;adapted->revive=original->revive;
        adapted->sourceMesh=original->sourceMesh;
        adapted->adaptedMeshes=merged.removedMeshes;adapted->adaptedBones=merged.mappedBones;
        adapted->handBodygroups=std::move(merged.bodygroups);
        Materials(*adapted);FindHandModels(*adapted);Geometry(*adapted);
        engine.Con_Printf("CSOLSupport: hands %s: adapted %d meshes, %d bones\n",original->name.c_str(),merged.removedMeshes,merged.mappedBones);
        original->adaptedHands=std::move(adapted);
    } catch(const std::exception& error) {
        engine.Con_Printf("CSOLSupport: hands %s: %s\n",original->name.c_str(),error.what());
    }
    return original->adaptedHands?original->adaptedHands.get():original;
}
EngineSpriteFrame* SpriteFrameAt(model_t* model,int frame,double time)
{
    if(!model || model->type!=mod_sprite)return nullptr;auto* sprite=(EngineSprite*)model->cache.data;
    if(!sprite || sprite->frames<1)return nullptr;const auto& desc=sprite->frame[std::clamp(frame,0,sprite->frames-1)];
    if(!desc.type)return desc.frame;
    struct Group{int count;float* intervals;EngineSpriteFrame* frames[1];};auto* group=(Group*)desc.frame;
    if(!group || group->count<1)return nullptr;const double full=group->intervals[group->count-1];if(full<=0)return nullptr;
    const double target=time-std::floor(time/full)*full;int i=0;while(i+1<group->count && target>=group->intervals[i])++i;return group->frames[i];
}
size_t AssetCount(){return assets.size();}
void EnsureGeometry(Asset& asset){if(!asset.vao)Geometry(asset);}
void ClearAssets(bool deleteGraphics)
{
    if(!deleteGraphics)for(auto& row:assets)if(row.second){row.second->vao=row.second->vbo=row.second->ibo=row.second->blendVbo=0;
        if(auto* hand=row.second->adaptedHands.get())hand->vao=hand->vbo=hand->ibo=hand->blendVbo=0;}
    modelAssets.clear();assets.clear();if(deleteGraphics)for(const auto& row:images)row.second.Release();images.clear();
    if(deleteGraphics)for(const auto& row:environments)glDeleteTextures(1,&row.second.texture);environments.clear();common.SetNull();commonLoaded=false;ResetHands(deleteGraphics);
}
}
