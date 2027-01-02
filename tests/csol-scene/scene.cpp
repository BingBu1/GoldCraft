// SPDX-License-Identifier: GPL-3.0-or-later
// Production scene.cpp and shaders execute on a real hidden GL context.
// Engine/asset fixtures supply poses and a small two-skin material mesh.
#include "../../native/csol/client/scene.cpp"
#include "../../native/csol/client/weapons/beamgun_scope.cpp"
#include <GLFW/glfw3.h>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <source_location>
static_assert(offsetof(engine_studio_api_t,StudioSetHeader)==0x8c);
static_assert(offsetof(engine_studio_api_t,SetRenderModel)==0x90);
namespace fixture {
using namespace csol::client;
int targetTag,frame=1,checks,poses,lightingCalls,eventCalls,geometryCalls;
double sceneTime=1;
FBO_Container_t* target=reinterpret_cast<FBO_Container_t*>(&targetTag);
std::array<float,16> world{1,0,0,0,0,1,0,0,0,0,1,0,0,0,0,1},projection=world;
cl_entity_t* current{};
cl_entity_t* local{};
bool thirdPerson{},cannonEventHandled{},gammaTarget{},networkEntity=true;
cvar_t gammaSetting{},textureGamma{},savedGammaBlend{};
int cannonEventCalls{},nativeEventCalls{};
cl_entity_t entity{},viewmodel{},ordinary{};
model_t model{},ordinaryModel{},sprite{};
Asset asset;
Bones bones{};
unsigned identity=1;
EngineSpriteFrame spriteFrames[2]{};
void check(bool value,const std::source_location where=std::source_location::current())
{++checks;if(!value){std::fprintf(stderr,"FAIL scene line %u GL %x\n",where.line(),glGetError());std::exit(1);}}
int pose(int flags){check(flags==0);check(entity.curstate.scale==1);++poses;return 1;}
void console(const char* fmt,...){std::fprintf(stderr,"unexpected console: %s\n",fmt);std::abort();}
}
#include "renderer_fixture.hpp"
namespace csol::client {
metahook_api_t* api{};mh_interface_t* interfaces{};
cl_enginefunc_t engine{};cl_exportfuncs_t downstream{};engine_studio_api_t studio{};
r_studio_interface_t* studioInterface{};ref_params_t view{};bool glewReady{};int* hostTextureCache{};
void* currentStudioHeader{};model_t* currentStudioModel{};
Asset::~Asset(){}
Asset* GetAsset(model_t* model){return model==&fixture::model?&fixture::asset:nullptr;}
Asset* ViewHandAsset(Asset* asset){return asset;}
std::pair<bool,Asset*> CachedAsset(model_t* model){return {true,GetAsset(model)};}
EngineSpriteFrame* SpriteFrameAt(model_t* model,int index,double){return model==&fixture::sprite?&fixture::spriteFrames[index%2]:nullptr;}
void ClearAssets(bool){} size_t AssetCount(){return 1;}
std::vector<std::byte> ReadResource(const char*){throw std::runtime_error("unexpected fixture resource read");}
GLuint UploadImage(const Image&){std::abort();}
void InitializeHands(){}void UpdateHands(){}
void ApplyHand(const Material&,GLuint&,float&,float&,float*){std::abort();}
model_t* LoadEngineModel(const char*){return nullptr;}
int SoulViewSkin(const cl_entity_t*){return -1;}
int BeamgunViewSkin(const cl_entity_t*){return -1;}
unsigned BeamEffectIdentity(const cl_entity_t* entity){return entity==&fixture::entity?fixture::identity:0;}
void PruneBeamEffects(){}void DrawBeamgunTracers(){}void DrawCannonSmoke(){}
// Independent particle systems are outside this mesh/event routing fixture.
void DrawScenarioSmoke(){}void DrawEliteVisuals(){}void DrawFrozenSmoke(){}
void DrawBalrog11Flame(){}void ResetBalrog11Flame(){}void ResetEmotionVoices(){}
MonsterContacts MonsterHits(const cl_entity_t*, const model_t*) noexcept { return {}; }
void DrawGuestCofOpaqueScene() noexcept{}void DrawParticleEffects(){}void ResetParticleEffects(){}
void InitializeStudioPoses(){}
void ResetStudioPoses(){}
void StudioPoseFrame(){}
void StudioPoseDiagnostics(std::ostream&){}
void InvalidateGuestCofAdmission() noexcept{}void ClearGuestCofScene() noexcept{}void GuestCofSceneFrame() noexcept{}
void GuestCofAdmissionDiagnostics(std::ostream&){}
bool GuestCofMuzzleStudioEvent(const mstudioevent_t*,const cl_entity_t*) noexcept{return false;}
bool GuestCofStudioEvent(const mstudioevent_t*,const cl_entity_t*) noexcept{return false;}
void Balrog11FlameDiagnostics(std::ostream&){}void RenderSettingsDiagnostics(std::ostream&){}
// Voice and weapon handedness are isolated boundaries of this mesh fixture.
bool EmotionVoiceStudioEvent(const mstudioevent_t*,const cl_entity_t*){return false;}
MeleeHandScope::MeleeHandScope(cl_entity_t*,int){}
MeleeHandScope::~MeleeHandScope(){}
void SirenWaveDiagnostics(std::ostream&){}
void BuyMenuDiagnostics(std::ostream&){}
bool MachinegunStudioEvent(const mstudioevent_t*,const cl_entity_t*){return false;}
bool NumericMuzzleStudioEvent(const mstudioevent_t*,const cl_entity_t*){++fixture::cannonEventCalls;return fixture::cannonEventHandled;}
void WeaponDiagnostics(std::ostream&){}void CameraDiagnostics(std::ostream&){}void ProjectileDiagnostics(std::ostream&){}
void CharacterDiagnostics(std::ostream&){}void PlayerAnimationDiagnostics(std::ostream&){}
const Character* ViewCharacter(){return nullptr;}
int CharacterHandSubmodel(const Asset&,int,int original,int){return original;}
int CameraIsThirdPerson(){return fixture::thirdPerson;}
void EnsureGeometry(Asset& a)
{
    if(a.vao)return;++fixture::geometryCalls;
    Vertex vertices[4]{};
    const float xy[4][2]={{-.8f,-.8f},{.8f,-.8f},{.8f,.8f},{-.8f,.8f}};
    for(int i=0;i<4;++i){vertices[i].position[0]=xy[i][0];vertices[i].position[1]=xy[i][1];vertices[i].normal[2]=1;}
    const unsigned indices[]={0,1,2,0,2,3};
    glGenVertexArrays(1,&a.vao);glBindVertexArray(a.vao);glGenBuffers(1,&a.vbo);glBindBuffer(GL_ARRAY_BUFFER,a.vbo);
    glBufferData(GL_ARRAY_BUFFER,sizeof(vertices),vertices,GL_STATIC_DRAW);
    glGenBuffers(1,&a.ibo);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,a.ibo);glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(indices),indices,GL_STATIC_DRAW);
    for(int i=0;i<3;++i){glEnableVertexAttribArray(i);glVertexAttribPointer(i,i==2?2:3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)(size_t(i)*12));}
    glEnableVertexAttribArray(3);glVertexAttribIPointer(3,2,GL_INT,sizeof(Vertex),(void*)offsetof(Vertex,bone));
    a.batches={{0,6,0,0,0}};
}
}
int main(int argc,char** argv)
{
    using namespace csol;using namespace csol::client;using namespace fixture;
    const bool opaqueGamma=argc>=2 && std::string_view(argv[1])=="--opaque-gamma";
    const bool worldTint=argc>=2 && std::string_view(argv[1])=="--world-tint";
    check(glfwInit()!=0);glfwWindowHint(GLFW_VISIBLE,GLFW_FALSE);glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR,3);glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR,3);
    glfwWindowHint(GLFW_OPENGL_PROFILE,GLFW_OPENGL_CORE_PROFILE);auto* window=glfwCreateWindow(32,32,"CSOL scene regression",nullptr,nullptr);check(window!=nullptr);
    glfwMakeContextCurrent(window);glewExperimental=GL_TRUE;check(glewInit()==GLEW_OK);while(glGetError()){}
    glewReady=true;graphicsContext=wglGetCurrentContext();RendererFixture host;renderer=&host;
    struct Post final:IMetaRendererPostScene {bool RegisterPostSceneCallbacks(IMetaRendererPostSceneCallbacks*)noexcept override{return true;}bool UnregisterPostSceneCallbacks(IMetaRendererPostSceneCallbacks*)noexcept override{return true;}} post;
    postRenderer=&post;cvar_t enable{};enable.value=1;enabled=&enable;
    cvar_t batchOption{};batchOption.value=1;studioWorldBatch=&batchOption;
    engine.GetViewModel=[](){return &viewmodel;};engine.GetClientTime=[]()->float{return float(sceneTime);};
    engine.GetLocalPlayer=[](){return local;};
    downstream.HUD_StudioEvent=[](const mstudioevent_t*,const cl_entity_t*){++nativeEventCalls;};
    mstudioevent_t numeric{};numeric.event=5001;std::strcpy(numeric.options,"103112");
    if(!opaqueGamma && !worldTint){
    cannonEventHandled=true;StudioEvent(&numeric,&viewmodel);check(cannonEventCalls==1&&nativeEventCalls==0);
    numeric.event=5021;StudioEvent(&numeric,&viewmodel);check(cannonEventCalls==2&&nativeEventCalls==0);
    cannonEventHandled=false;StudioEvent(&numeric,&viewmodel);check(cannonEventCalls==3&&nativeEventCalls==1);
    numeric.event=5004;std::strcpy(numeric.options,"weapons/cannon_draw.wav");StudioEvent(&numeric,&viewmodel);check(cannonEventCalls==4&&nativeEventCalls==2);
    StudioEvent(nullptr,&viewmodel);check(cannonEventCalls==5&&nativeEventCalls==3);
    }
    engine.pfnGetCvarPointer=[](const char*)->cvar_t*{return nullptr;};
    engine.Con_Printf=console;
    studio.GetTimes=[](int* f,double* t,double* old){*f=frame;*t=sceneTime;*old=sceneTime-.01;};
    if(argc==3 && std::string_view(argv[1])=="--scene-diagnostics")
    {
        const auto path=std::filesystem::absolute(argv[2]);
        check(!std::filesystem::exists(path));
        goldcraft::diagnostics::Config config;
        config.log_enabled=false;
        config.status_path=path;
        check(diagnosticIo.start(std::move(config)));
        SceneFrame();
        SceneFrame();
        check(diagnosticIo.stats().snapshot_submitted==1);
        sceneTime+=.125;
        SceneFrame();
        ShutdownSceneDiagnostics();
        SceneFrame();
        const auto stats=diagnosticIo.stats();
        check(stats.active_workers==0 && stats.snapshot_submitted==2 && !stats.snapshot_errors);
        std::ifstream snapshot(path,std::ios::binary);
        std::string bytes{std::istreambuf_iterator<char>(snapshot),{}};
        check(bytes.starts_with("{\"time\":1.125,") && bytes.ends_with("}}"));
        check(bytes.find("\"handAdapter\"")!=bytes.npos);
        std::printf("scene snapshots passed, %zu bytes\n",bytes.size());
        return 0;
    }
    if(argc==2 && std::string_view(argv[1])=="--scene-lookup")
    {
        check(!WorldWeaponFor(nullptr) && !WorldWeaponFor(&entity));
        std::array<const cl_entity_t*,256> queries{};
        for(size_t i=0;i<worldWeapons.size();++i)
        {
            auto& slot=worldWeapons[i];
            check(!WorldWeaponFor(&slot.entity));
            slot.source=&entity;
            check(WorldWeaponFor(&slot.entity)==&slot);
            queries[2*i]=&slot.entity;
            queries[2*i+1]=&entity;
        }
        unsigned hits=0;
        const auto begin=std::chrono::steady_clock::now();
        for(unsigned n=0;n<4096;++n)
            for(auto* query:queries)hits+=WorldWeaponFor(query)!=nullptr;
        const auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-begin);
        check(hits==4096*128);
        std::printf("lookup hits=%u elapsed_ms=%.4f\n",hits,elapsed.count());
        return 0;
    }
    studio.StudioGetBoneTransform=[]()->float****{return reinterpret_cast<float****>(bones.data());};
    studio.StudioGetLightTransform=studio.StudioGetBoneTransform;
    studio.StudioDynamicLight=[](cl_entity_t* e,alight_t* l){check(current==e);++lightingCalls;l->ambientlight=255;l->color[0]=l->color[1]=l->color[2]=1;};
    studio.StudioEntityLight=[](alight_t*){};studio.GetCurrentEntity=[](){return current;};
    studio.Mod_Extradata=[](model_t* m)->void*{check(m==&model);return asset.bytes.data();};
    studio.StudioSetHeader=[](void* h){currentStudioHeader=h;};studio.SetRenderModel=[](model_t* m){currentStudioModel=m;};
    studio.GetModelByIndex=[](int)->model_t*{return &model;};
    studio.StudioClientEvents=[](){check(current==&entity);++eventCalls;};
    bones[0][0][0]=bones[0][1][1]=bones[0][2][2]=1;
    asset.bytes.resize(sizeof(studiohdr_t)+sizeof(mstudiobodyparts_t)+sizeof(mstudioseqdesc_t)+4);
    auto* h=reinterpret_cast<studiohdr_t*>(asset.bytes.data());h->numbones=1;h->numbodyparts=1;h->numskinref=1;h->numskinfamilies=2;h->numseq=1;
    h->bodypartindex=sizeof(*h);h->seqindex=h->bodypartindex+sizeof(mstudiobodyparts_t);h->skinindex=h->seqindex+sizeof(mstudioseqdesc_t);
    auto* group=reinterpret_cast<mstudiobodyparts_t*>(asset.bytes.data()+h->bodypartindex);group->base=group->nummodels=1;
    auto* seq=reinterpret_cast<mstudioseqdesc_t*>(asset.bytes.data()+h->seqindex);seq->numframes=2;seq->fps=30;
    reinterpret_cast<short*>(asset.bytes.data()+h->skinindex)[1]=1;
    entity.model=&model;ordinary.model=&ordinaryModel;entity.curstate.scale=.5f;entity.curstate.framerate=1;current=&entity;
    auto texture=[](std::array<unsigned char,4> color){GLuint t;glGenTextures(1,&t);glBindTexture(GL_TEXTURE_2D,t);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,color.data());glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_NEAREST);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_NEAREST);return t;};
    Material material;material.width=material.height=1;material.special=true;material.cull=false;material.blend=Blend::Alpha;material.texture=texture({255,0,0,128});
    asset.materials.push_back(material);material.texture=texture({0,255,0,128});asset.materials.push_back(material);
    GLuint fbo,color,depth;glGenFramebuffers(1,&fbo);glBindFramebuffer(GL_FRAMEBUFFER,fbo);
    color=texture({0,0,0,0});glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,32,32,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,color,0);
    glGenTextures(1,&depth);glBindTexture(GL_TEXTURE_2D,depth);glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,32,32,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);glFramebufferTexture2D(GL_FRAMEBUFFER,GL_DEPTH_STENCIL_ATTACHMENT,GL_TEXTURE_2D,depth,0);
    check(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);glViewport(0,0,32,32);
    MetaRendererPostSceneFrame descriptor{};descriptor.struct_size=sizeof(descriptor);descriptor.flags=META_POST_SCENE_GAMMA;descriptor.frame_number=frame;
    std::copy(world.begin(),world.end(),descriptor.world_matrix);std::copy(projection.begin(),projection.end(),descriptor.projection_matrix);
    auto pixel=[](){std::array<unsigned char,4> p{};glReadPixels(16,16,1,1,GL_RGBA,GL_UNSIGNED_BYTE,p.data());return p;};
    auto clear=[&](double z=1){glDepthMask(1);glStencilMask(255);glClearColor(0,0,1,1);glClearDepth(z);glClearStencil(73);glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT|GL_STENCIL_BUFFER_BIT);};
    auto queue=[&](){current=&entity;check(DrawModel(&entity,STUDIO_RENDER|STUDIO_EVENTS,pose));};
    if(worldTint)
    {
        // Expected RGB is calculated from fixture inputs, not production
        // uniforms/state. The original tint stage follows gamma lighting.
        gammaSetting.value=textureGamma.value=2;
        static cvar_t lightGamma{},brightness{},lambert{};
        lightGamma.value=1;brightness.value=0;lambert.value=1.5f;
        engine.pfnGetCvarPointer=[](const char* name)->cvar_t*
        {
            if(!std::strcmp(name,"gamma"))return &gammaSetting;
            if(!std::strcmp(name,"texgamma"))return &textureGamma;
            if(!std::strcmp(name,"lightgamma"))return &lightGamma;
            if(!std::strcmp(name,"brightness"))return &brightness;
            if(!std::strcmp(name,"lambert"))return &lambert;
            if(!std::strcmp(name,"r_gamma_blend"))return &savedGammaBlend;
            return nullptr;
        };
        engine.GetEntityByIndex=[](int index)->cl_entity_t*
        {return networkEntity && index==entity.index?&entity:nullptr;};
        studio.StudioDynamicLight=[](cl_entity_t* e,alight_t* l)
        {
            check(current==e);++lightingCalls;l->ambientlight=144;l->shadelight=48;
            l->color[0]=.6f;l->color[1]=.8f;l->color[2]=1;
            l->plightvec[0]=0;l->plightvec[1]=0;l->plightvec[2]=.5f;
        };
        model.type=mod_studio;std::strcpy(model.name,"models/monster/tint_fixture.mdl");
        entity.index=42;entity.player=0;entity.curstate.number=42;
        entity.curstate.scale=1;entity.curstate.skin=0;entity.curstate.weaponmodel=0;
        entity.curstate.rendermode=0;entity.curstate.renderfx=0;
        identity=0;asset.special=true;
        asset.materials.resize(1);asset.materials.reserve(2);
        auto& mat=asset.materials[0];
        const GLuint greyTexture=mat.texture;
        glBindTexture(GL_TEXTURE_2D,greyTexture);const unsigned char grey[]{128,128,128,255};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,grey);
        const auto ordinaryPolicy=ParseMaterialPolicy("ordinary.bmp");
        const auto setOrdinary=[&]{static_cast<MaterialPolicy&>(mat)=ordinaryPolicy;mat.flags=0;mat.texture=greyTexture;mat.cull=false;mat.depth=true;mat.blend=Blend::Opaque;};
        setOrdinary();EnsureGeometry(asset);Program();
        // Ordinary studio surfaces cull GL_FRONT; unlike the earlier special
        // two-sided fixture, this mesh needs the host's visible winding.
        const unsigned clockwise[]{0,2,1,0,3,2};
        glBindVertexArray(asset.vao);glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,asset.ibo);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER,sizeof(clockwise),clockwise,GL_STATIC_DRAW);
        const auto resetEntity=[&]
        {
            entity.model=&model;entity.player=0;entity.curstate.weaponmodel=0;
            entity.curstate.rendermode=0;entity.curstate.renderfx=0;networkEntity=true;
            std::strcpy(model.name,"models/monster/tint_fixture.mdl");
            engine.GetViewModel=[](){return &viewmodel;};
        };
        const auto expectedPixel=[&](const std::array<unsigned char,3>& tint,bool gamma,bool applies,bool fullbright)
        {
            // normal=(0,0,1), light=(0,0,.5): Lambert=(.5+1.5-1)/1.5.
            const double illumination=144.+48.-48.*(1./1.5);
            const double level=illumination/255.;
            const double light=level>.125?.125+(level-.125)/.875*.875:level;
            const double exponent=gamma?.5:1.;
            const double lighting[3]={.6,.8,1.};
            const bool zero=tint==std::array<unsigned char,3>{0,0,0};
            std::array<int,3> result{};
            for(int channel=0;channel<3;++channel)
            {
                const double modulation=applies && !zero?tint[channel]/255.:1.;
                const double lit=fullbright?1.:std::pow(lighting[channel]*light,exponent);
                result[channel]=int(std::lround(255.*std::pow(128./255.,2.*exponent)*lit*
                    std::pow(modulation,gamma?1.:2.)));
            }
            return result;
        };
        const auto render=[&](const std::array<unsigned char,3>& tint,bool gamma,bool opaque,bool applies,bool fullbright,const char* label)
        {
            ++frame;sceneTime+=.1;descriptor.frame_number=frame;
            descriptor.flags=gamma?META_POST_SCENE_GAMMA:META_POST_SCENE_LINEAR;
            gammaTarget=gamma;savedGammaBlend.value=gamma?0.f:1.f;
            entity.curstate.rendercolor={tint[0],tint[1],tint[2]};
            current=&entity;currentStudioModel=&model;currentStudioHeader=h;
            clear();glDisable(GL_STENCIL_TEST);glDepthFunc(GL_LESS);
            check(DrawWorldWeaponPoints());const int captured=lightingCalls;
            // Deliberately install another context after capture; draw must
            // preserve it and must not query scene lighting or source RGB again.
            entity.curstate.rendercolor={1,2,3};
            current=&ordinary;currentStudioModel=&ordinaryModel;currentStudioHeader=nullptr;
            if(opaque)DrawOwnedOpaque();else DrawOwnedWorld(descriptor);
            const auto actual=pixel();const auto expected=expectedPixel(tint,gamma,applies,fullbright);
            std::printf("world tint %s gamma=%d opaque=%d rgb=%d,%d,%d expected=%d,%d,%d\n",label,int(gamma),int(opaque),actual[0],actual[1],actual[2],expected[0],expected[1],expected[2]);
            for(int channel=0;channel<3;++channel)check(std::abs(int(actual[channel])-expected[channel])<=2);
            check(lightingCalls==captured && current==&ordinary);
            check(currentStudioModel==&ordinaryModel && currentStudioHeader==nullptr);
            check(glGetError()==GL_NO_ERROR);
            if(opaque){DrawOwnedWorld(descriptor);check(pixel()==actual);}
        };
        const std::array<unsigned char,3> green{80,228,91},blue{128,128,255},white{255,255,255},zero{0,0,0};
        for(bool gamma:{true,false})for(bool opaque:{true,false})
            for(const auto& tint:{green,white,blue,zero,green})render(tint,gamma,opaque,true,false,"alternating");
        // Ordinary assets must be taken over for a qualifying nonwhite tint.
        asset.special=false;render(green,true,true,true,false,"ordinary-asset");
        const auto reject=[&](const std::array<unsigned char,3>& tint)
        {
            ++frame;sceneTime+=.1;entity.curstate.rendercolor={tint[0],tint[1],tint[2]};
            current=&entity;currentStudioModel=&model;currentStudioHeader=h;
            check(!DrawWorldWeaponPoints());
        };
        reject(white);reject(zero);
        networkEntity=false;reject(green);resetEntity();
        entity.player=1;reject(green);resetEntity();
        engine.GetViewModel=[](){return &entity;};reject(green);resetEntity();
        std::strcpy(model.name,"models/p_tint_fixture.mdl");reject(green);resetEntity();
        entity.curstate.rendermode=1;reject(green);resetEntity();
        entity.curstate.renderfx=1;reject(green);resetEntity();
        mat.flags|=STUDIO_NF_FULLBRIGHT;reject(green);setOrdinary();
        mat.flags|=STUDIO_NF_CHROME;reject(green);setOrdinary();
        asset.materials.push_back(mat);asset.materials.back().flags|=STUDIO_NF_CHROME;
        reject(green);asset.materials.pop_back();
        static_cast<MaterialPolicy&>(mat)=ParseMaterialPolicy("$0a_special.tga");reject(green);setOrdinary();
        // Existing special-asset ownership is retained, but excluded surfaces
        // and non-network entities must not receive the new tint modulation.
        asset.special=true;
        for(bool gamma:{true,false})
        {
            mat.flags|=STUDIO_NF_FULLBRIGHT;render(green,gamma,true,false,true,"fullbright");setOrdinary();
            mat.special=true;render(blue,gamma,true,false,true,"special-material");setOrdinary();
            networkEntity=false;render(green,gamma,true,false,false,"not-network");resetEntity();
            std::strcpy(model.name,"models/p_tint_fixture.mdl");render(blue,gamma,true,false,false,"attached");resetEntity();
        }
        ClearScene();glewReady=true;graphicsContext=wglGetCurrentContext();renderer=&host;postRenderer=&post;
        Program();render(zero,true,false,true,false,"new-session-zero");render(blue,false,true,true,false,"new-session-blue");
        std::printf("PASS world tint %d checks; GPU=%s\n",checks,glGetString(GL_RENDERER));
        ClearScene();glfwDestroyWindow(window);glfwTerminate();return 0;
    }
    if(argc>=2 && std::string_view(argv[1])=="--world-batch")
    {
        EnsureGeometry(asset);Program();
        asset.materials[0].blend=asset.materials[1].blend=Blend::Opaque;
        auto compare=[&](bool gamma,bool batched)
        {
            gammaTarget=gamma;
            worldStats={};
            clear();
            GLState save;
            opaquePrepass=true;
            WorldSubmission pass;
            auto* sink=batched?&pass:nullptr;
            State instance;
            instance.asset=&asset;
            instance.model=&model;
            instance.bones=bones;
            instance.lightColor={1,1,1};
            instance.ambient=255;
            std::vector<std::array<unsigned char,4>> colors;
            for(int i=0;i<200;++i)
            {
                entity.curstate.skin=(i/4)&1;
                auto& mat=asset.materials[entity.curstate.skin];
                mat.flags=(i&1)?STUDIO_NF_FLATSHADE:0;
                mat.depth=(i%3)!=1;
                mat.cull=(i%5)==3;
                if(i==100)
                {
                    // An intervening engine draw can replace all these states.
                    glUseProgram(0);glActiveTexture(GL_TEXTURE1);glBindVertexArray(0);
                    glDisable(GL_DEPTH_TEST);glCullFace(GL_BACK);pass.Invalidate();
                }
                glDepthMask(GL_TRUE);glClear(GL_DEPTH_BUFFER_BIT);
                if(i)glDepthMask(((i-1)%3)!=1);
                DrawAsset(&entity,asset,instance,0,sink);
                colors.push_back(pixel());
                check(glGetError()==GL_NO_ERROR);
                GLboolean depthMask{};
                glGetBooleanv(GL_DEPTH_WRITEMASK,&depthMask);
                check(bool(depthMask)==mat.depth);
                check(bool(glIsEnabled(GL_CULL_FACE))==mat.cull);
            }
            opaquePrepass=false;
            postFrame=&descriptor;
            WorldSubmission transparent;
            for(int i=0;i<200;++i)
                DrawAsset(&entity,asset,instance,1,batched?&transparent:nullptr);
            postFrame=nullptr;
            check(worldStats.meshes==200 && worldStats.assets==400);
            check(worldStats.cameras==(batched?2:400));
            check(worldStats.palettes==(batched?200:400));
            check(worldStats.paletteBytes==worldStats.palettes*48);
            check(worldStats.materials==(batched?50:200));
            check(worldStats.empty==(batched?200:0));
            check(colors[0][0]>0 && colors[4][1]>0 && colors[0]!=colors[4]);
            return colors;
        };
        for(bool gamma:{false,true})
        {
            const auto reference=compare(gamma,false);
            check(reference==compare(gamma,true));
        }
        std::printf("PASS studio world batch %d checks, GPU=%s\n",checks,glGetString(GL_RENDERER));
        ClearScene();glfwDestroyWindow(window);glfwTerminate();return 0;
    }
    if(opaqueGamma)
    {
        // A fullbright mid-grey texel becomes 128 in a gamma target and about
        // 64 in a linear target with both exponents set to 2. The expected
        // bytes are independent of the production Camera() source selection.
        const int scenario=argc==3?std::atoi(argv[2]):0;check(scenario>=0&&scenario<6);
        gammaSetting.value=textureGamma.value=2;
        engine.pfnGetCvarPointer=[](const char* name)->cvar_t*
        {
            if(!std::strcmp(name,"gamma"))return &gammaSetting;
            if(!std::strcmp(name,"texgamma"))return &textureGamma;
            if(!std::strcmp(name,"r_gamma_blend"))return &savedGammaBlend;
            return nullptr;
        };
        auto& opaque=asset.materials[0];opaque.blend=Blend::Opaque;opaque.depth=true;opaque.flags|=STUDIO_NF_FULLBRIGHT;
        glBindTexture(GL_TEXTURE_2D,opaque.texture);const unsigned char grey[]{128,128,128,255};
        glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,1,1,0,GL_RGBA,GL_UNSIGNED_BYTE,grey);
        EnsureGeometry(asset);Program();
        auto history=[&](bool gamma)
        {descriptor.flags=gamma?META_POST_SCENE_GAMMA:META_POST_SCENE_LINEAR;DrawOwnedWorld(descriptor);};
        auto render=[&](bool gamma,bool saved,const char* label)
        {
            gammaTarget=gamma;savedGammaBlend.value=saved?1.f:0.f;
            ++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();queue();
            const int lightCount=lightingCalls;
            DrawOwnedOpaque();const auto actual=pixel();const int expected=gamma?128:64;
            std::printf("opaque gamma case=%d %s target=%d saved=%d rgb=%d,%d,%d expected=%d\n",
                scenario,label,int(gamma),int(saved),actual[0],actual[1],actual[2],expected);
            for(int channel=0;channel<3;++channel)check(std::abs(int(actual[channel])-expected)<=1);
            check(lightingCalls==lightCount);
            float writtenDepth;glReadPixels(16,16,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&writtenDepth);check(writtenDepth<.51f);
            descriptor.flags=gamma?META_POST_SCENE_GAMMA:META_POST_SCENE_LINEAR;
            DrawOwnedWorld(descriptor);check(pixel()==actual);check(glGetError()==GL_NO_ERROR);
        };
        if(scenario==0)render(false,true,"first-linear");
        if(scenario==1)render(true,false,"first-gamma");
        if(scenario==2){history(true);render(false,false,"previous-gamma");}
        if(scenario==3){history(false);render(true,true,"previous-linear");}
        if(scenario==4){render(false,false,"before-toggle");render(true,true,"after-toggle");}
        if(scenario==5)
        {
            history(true);ClearScene();
            glewReady=true;graphicsContext=wglGetCurrentContext();renderer=&host;postRenderer=&post;
            Program();render(false,false,"new-session");
        }
        std::printf("PASS opaque gamma %d checks; GPU=%s\n",checks,glGetString(GL_RENDERER));
        ClearScene();glfwDestroyWindow(window);glfwTerminate();return 0;
    }
    check(!DrawModel(&ordinary,STUDIO_RENDER,pose));check(poses==0);
    clear();queue();check(geometryCalls==1&&entity.curstate.scale==.5f);check(std::abs(states[&entity].bones[0][0][0]-.5f)<1e-6f);
    const int lightBefore=lightingCalls;current=&ordinary;ordinaryModel.type=mod_brush;
    currentStudioHeader=nullptr;currentStudioModel=&ordinaryModel;
    glEnable(GL_STENCIL_TEST);glStencilFunc(GL_NEVER,0,255);glDepthFunc(GL_GREATER);glDepthMask(1);
    DrawOwnedWorld(descriptor);auto p=pixel();check(p[0]>=127&&p[0]<=129&&p[2]>=126&&p[2]<=128);check(lightingCalls==lightBefore&&eventCalls==1&&current==&ordinary);
    check(currentStudioHeader==nullptr && currentStudioModel==&ordinaryModel);
    GLint function;GLboolean mask;glGetIntegerv(GL_DEPTH_FUNC,&function);glGetBooleanv(GL_DEPTH_WRITEMASK,&mask);check(function==GL_GREATER&&mask&&glIsEnabled(GL_STENCIL_TEST));
    float z;unsigned char stencil;glReadPixels(16,16,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&z);glReadPixels(16,16,1,1,GL_STENCIL_INDEX,GL_UNSIGNED_BYTE,&stencil);check(z==1&&stencil==73);
    glDisable(GL_STENCIL_TEST);clear(.25);queue();DrawOwnedWorld(descriptor);check(pixel()[0]==0&&pixel()[2]==255&&eventCalls==1);
    // A queued reflection/other view is never emitted in the main post scene.
    clear();world[12]=10;queue();world[12]=0;DrawOwnedWorld(descriptor);check(pixel()[0]==0);
    clear();queue();++identity;DrawOwnedWorld(descriptor);check(pixel()[0]==0);ForgetSceneEntity(&entity);check(!states.contains(&entity));
    // Reused entity and changed skin: fresh pose/event state, green alpha material.
    ++frame;sceneTime+=.1;descriptor.frame_number=frame;entity.curstate.skin=1;queue();clear();DrawOwnedWorld(descriptor);p=pixel();check(p[0]==0&&p[1]>=127&&p[2]>=126&&eventCalls==2);
    check(geometryCalls==1);check(glGetError()==GL_NO_ERROR);
    // Charge bindSpr follows the selected skin and advances the real shader's
    // sampled texture; all-zero alpha stays invisible instead of a black card.
    asset.config.Sprites.push_back({1,"fixture.spr",30,{{0,true,false,0,0,0,1}}});
    sprite.numframes=3;asset.sprites.push_back(&sprite);asset.materials[1].sprite=0;
    spriteFrames[0].texture=texture({0,0,0,0});spriteFrames[1].texture=texture({255,0,0,255});
    ForgetSceneEntity(&entity);++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();queue();DrawOwnedWorld(descriptor);check(pixel()[0]==0&&pixel()[2]==255);
    ++frame;sceneTime+=1.1/30;descriptor.frame_number=frame;clear();queue();DrawOwnedWorld(descriptor);check(pixel()[0]==255&&pixel()[2]==0);
    check(eventCalls==4);check(glGetError()==GL_NO_ERROR);
    // The ordinary brush context above must never be passed to Mod_Extradata.
    // A dropped special weapon uses its real host pose; ordinary models still
    // fall through. Reuse/model changes cancel a queued world-weapon draw.
    ForgetSceneEntity(&entity);identity=0;model.type=mod_studio;std::strcpy(model.name,"models/w_fixture.mdl");asset.special=true;
    entity.curstate.skin=0;entity.curstate.scale=1;current=&entity;currentStudioModel=&model;
    ++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();
    check(DrawWorldWeaponPoints());DrawOwnedWorld(descriptor);check(pixel()[0]>=127);
    ++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();current=&entity;
    check(DrawWorldWeaponPoints());entity.model=&ordinaryModel;DrawOwnedWorld(descriptor);check(pixel()[0]==0&&pixel()[2]==255);entity.model=&model;
    // Opaque world geometry must write depth, while transparent layers do not.
    asset.materials[0].blend=Blend::Opaque;
    ++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();current=&entity;
    check(DrawWorldWeaponPoints());DrawOwnedWorld(descriptor);
    float depthValue;glReadPixels(16,16,1,1,GL_DEPTH_COMPONENT,GL_FLOAT,&depthValue);check(depthValue<.51f);
    // CS sets only the header for a held model; SetRenderModel stays on the
    // player. The player's own header must never be mistaken for that weapon.
    std::strcpy(model.name,"models/p_fixture.mdl");ordinaryModel.type=mod_studio;
    entity.model=&ordinaryModel;entity.curstate.weaponmodel=1;currentStudioModel=&ordinaryModel;
    currentStudioHeader=nullptr;check(!DrawWorldWeaponPoints());
    currentStudioHeader=asset.bytes.data();++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();
    check(DrawWorldWeaponPoints());DrawOwnedWorld(descriptor);check(pixel()[0]>=127);
    // Namespaced held models follow the actual weapon/header identity too.
    const std::string oldPlayerName=ordinaryModel.name;entity.player=1;
    std::strcpy(ordinaryModel.name,"models/player/csol_fixture.mdl");
    for(const char* path:{"models/guest/cof/glock/p_glock.mdl","models/mod/held.mdl"})
    {
        std::strcpy(model.name,path);++frame;sceneTime+=.1;descriptor.frame_number=frame;clear();
        currentStudioHeader=asset.bytes.data();check(DrawWorldWeaponPoints());
        DrawOwnedWorld(descriptor);check(pixel()[0]>=127);
        check(currentStudioModel==&ordinaryModel&&entity.model==&ordinaryModel);
        currentStudioHeader=nullptr;check(!DrawWorldWeaponPoints());
    }
    std::strcpy(model.name,"models/p_fixture.mdl");
    std::strcpy(ordinaryModel.name,oldPlayerName.c_str());entity.player=0;currentStudioHeader=asset.bytes.data();
    // Local first-person lower-body draws must fall through to the host's
    // clipping. Remote/third-person held weapons retain custom materials.
    local=&entity;clear();check(!DrawWorldWeaponPoints());DrawOwnedWorld(descriptor);
    check(pixel()[0]==0&&pixel()[2]==255);
    thirdPerson=true;clear();check(DrawWorldWeaponPoints());DrawOwnedWorld(descriptor);check(pixel()[0]>=127);
    clear();check(DrawWorldWeaponPoints());thirdPerson=false;DrawOwnedWorld(descriptor);
    check(pixel()[0]==0&&pixel()[2]==255); // queued before a same-frame view change
    local=&ordinary;clear();check(DrawWorldWeaponPoints());DrawOwnedWorld(descriptor);check(pixel()[0]>=127);
    local=nullptr;
    entity.curstate.weaponmodel=0;entity.model=&model;currentStudioModel=&model;
    // The viewmodel without a hand alias still reaches the real scoped event
    // route. Keep its native identity and header on repeated event draws.
    engine.GetViewModel=[](){return &entity;};current=&entity;
    h->length=int(asset.bytes.size());currentStudioHeader=h;
    const auto nativeModel=entity.model;const auto nativeIndex=entity.curstate.modelindex;
    const int eventsBefore=eventCalls;
    check(DrawModel(&entity,STUDIO_EVENTS,pose));
    check(DrawModel(&entity,STUDIO_EVENTS,pose));
    check(eventCalls==eventsBefore+2 && entity.model==nativeModel && entity.curstate.modelindex==nativeIndex && currentStudioHeader==h);
    engine.GetViewModel=[](){return &viewmodel;};
    // Real HUD shader draws once per frame; no VGUI retained polygon batch.
    attempted[1]=true;textures[1][0]=texture({255,0,0,128});
    clear();glEnable(GL_DEPTH_TEST);glDepthMask(GL_TRUE);glEnable(GL_STENCIL_TEST);
    GLint programBefore;glGetIntegerv(GL_CURRENT_PROGRAM,&programBefore);
    DrawBeamScope(BeamgunLEId,32,32,0);p=pixel();check(p[0]>=127&&p[0]<=129&&p[2]>=126&&p[2]<=128);
    GLint programAfter;glGetIntegerv(GL_CURRENT_PROGRAM,&programAfter);glGetBooleanv(GL_DEPTH_WRITEMASK,&mask);
    check(programBefore==programAfter&&mask&&glIsEnabled(GL_STENCIL_TEST)&&glIsEnabled(GL_DEPTH_TEST));
    clear();DrawBeamScope(BeamgunLEId,32,32,0);check(pixel()==p);check(glGetError()==GL_NO_ERROR);
    ResetBeamScope();
    // Real 66x160 NPOT uploads with asymmetric transparent margins expose
    // padded-VGUI UVs that a solid 1x1 texture cannot detect.
    glDisable(GL_STENCIL_TEST);
    for(int resource=0;resource<(argc>1?2:1);++resource)for(int variant=0;variant<2;++variant)
    {
        std::array<std::array<unsigned char,4>,66*160> background{},fill{};
        for(int y=0;y<160;++y)for(int x=0;x<66;++x)
        {
            if(x>=9&&x<=57&&y>=6&&y<=154&&(x<13||x>53||y<10||y>150))
                background[y*66+x]={230,170,40,255};
            if(x>=14&&x<=52&&y>=11&&y<=149)
                fill[y*66+x]={static_cast<unsigned char>(variant?30:180),
                    static_cast<unsigned char>(40+y),static_cast<unsigned char>(60+x*2),255};
        }
        if(resource)
        {
            auto read=[&](const char* suffix,auto& pixels){
                const auto path=std::filesystem::path(argv[1])/(std::string(variant?"beamgunle_gauge":"beamgun_gauge")+suffix+".tga");
                std::ifstream file(path,std::ios::binary|std::ios::ate);check(bool(file));
                std::vector<std::byte> bytes(static_cast<size_t>(file.tellg()));file.seekg(0);
                file.read(reinterpret_cast<char*>(bytes.data()),bytes.size());check(bool(file));
                const auto image=DecodeTGA(bytes);check(image.Width==66&&image.Height==160);
                std::memcpy(pixels.data(),image.RGBA.data(),image.RGBA.size());
            };
            read("_bg",background);read("",fill);
        }
        attempted[variant]=true;
        auto upload=[&](const auto& data){auto id=texture({0,0,0,0});glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,66,160,0,GL_RGBA,GL_UNSIGNED_BYTE,data.data());
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);return id;};
        glDeleteTextures(2,textures[variant].data()+3);
        textures[variant][3]=upload(background);textures[variant][4]=upload(fill);
        auto blend=[](auto& result,const auto& data,double u,double v){
            const double px=u*66-.5,py=v*160-.5;
            const int ix=int(std::floor(px)),iy=int(std::floor(py));const double fx=px-ix,fy=py-iy;
            std::array<double,4> sample{};
            for(int yy=0;yy<2;++yy)for(int xx=0;xx<2;++xx)
            {
                const auto& p=data[std::clamp(iy+yy,0,159)*66+std::clamp(ix+xx,0,65)];
                const double weight=(xx?fx:1-fx)*(yy?fy:1-fy);
                for(int c=0;c<4;++c)sample[c]+=weight*p[c];
            }
            for(int c=0;c<3;++c)result[c]=std::round(sample[c]*sample[3]/255+result[c]*(1-sample[3]/255));
        };
        for(const auto size:std::array<std::array<int,2>,3>{{{640,480},{1280,720},{1920,1080}}})
        {
            const int width=size[0],height=size[1];
            glBindTexture(GL_TEXTURE_2D,color);glTexImage2D(GL_TEXTURE_2D,0,GL_RGBA8,width,height,0,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
            glBindTexture(GL_TEXTURE_2D,depth);glTexImage2D(GL_TEXTURE_2D,0,GL_DEPTH24_STENCIL8,width,height,0,GL_DEPTH_STENCIL,GL_UNSIGNED_INT_24_8,nullptr);
            glViewport(0,0,width,height);check(glCheckFramebufferStatus(GL_FRAMEBUFFER)==GL_FRAMEBUFFER_COMPLETE);
            const float scale=height>768?height/768.f:1.f;
            const int left=int(width*.5f-66*scale),right=width/2,top=int((height-160*scale)*.5f),bottom=int((height+160*scale)*.5f);
            std::vector<std::array<unsigned char,4>> pixels(size_t(width)*height);
            for(const float input:{0.f,.25f,.625f,1.f,2.f,-.5f,std::numeric_limits<float>::quiet_NaN(),std::numeric_limits<float>::infinity()})
            {
                const double ratio=std::isfinite(input)?std::clamp(double(input),0.,1.):0.;
                clear();DrawBeamScope(variant?BeamgunLEId:BeamgunId,width,height,input);
                glReadPixels(0,0,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels.data());
                const int fillTop=int((height-160*scale)*.5f+(1-ratio)*160*scale);
                for(int y=top-2;y<bottom+2;++y)for(int x=left-2;x<right+2;++x)
                {
                    std::array<double,3> expected{0,0,255};
                    if(ratio>0&&x>=left&&x<right&&y>=top&&y<bottom)
                    {
                        const double u=(x+.5-left)/(right-left),v=(y+.5-top)/(bottom-top);
                        blend(expected,background,u,v);
                        if(y>=fillTop)
                        {
                            blend(expected,fill,u,(1-ratio)+(y+.5-fillTop)*ratio/(bottom-fillTop));
                        }
                    }
                    const auto actual=pixels[size_t(height-1-y)*width+x];
                    const bool matches=std::abs(actual[0]-expected[0])<=2&&std::abs(actual[1]-expected[1])<=2&&std::abs(actual[2]-expected[2])<=2;
                    if(!matches){std::fprintf(stderr,"scope resource=%d variant=%d size=%dx%d ratio=%g pixel=%d,%d actual=%d,%d,%d expected=%.0f,%.0f,%.0f\n",resource,variant,width,height,ratio,x,y,actual[0],actual[1],actual[2],expected[0],expected[1],expected[2]);}
                    check(matches);
                }
                check(glGetError()==GL_NO_ERROR);
            }
        }
    }
    ResetBeamScope();
    std::printf("PASS production scene GL %d checks; GPU=%s\n",checks,glGetString(GL_RENDERER));
    ClearScene();glfwDestroyWindow(window);glfwTerminate();return 0;
}
