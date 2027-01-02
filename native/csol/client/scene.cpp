// SPDX-License-Identifier: GPL-3.0-or-later
#include "assets.hpp"
#include "sequence_guard.hpp"
#include "scenario/core/siren_wave.hpp"
#include "characters.hpp"
#include "buy_menu.hpp"
#include "player_animation.hpp"
#include "stock_hands.hpp"
#include "weapons/weapons.hpp"
#include "weapons/beamgun.hpp"
#include "weapons/soulreaperex.hpp"
#include "weapons/cannon.hpp"
#include "weapons/guest_cof_effects.hpp"
#include "weapons/guest_cof_light_equipment.hpp"
#include "weapons/guest_cof_muzzle.hpp"
#include "weapons/guest_cof_admission.hpp"
#include "weapons/guest_cof_scene.hpp"
#include "weapons/melee.hpp"
#include "emotion_voice.hpp"
#include "scenario/core/scenario_smoke.hpp"
#include "weapons/balrog11_flame.hpp"
#include "render_settings.hpp"
#include "scenario/monsters/elite_visuals.hpp"
#include "scenario/monsters/frozen_smoke.hpp"
#include "scenario/core/particle_effects.hpp"
#include "scenario/core/body_stains.hpp"
#include "scenario/monsters/dismemberment.hpp"
#include "scenario/core/ammo_enchant.hpp"
#include "camera.hpp"
#include "weapons/projectiles.hpp"
#include "gl_state.hpp"
#include "../events.hpp"
#include "../parts.hpp"
#include "../presentation.hpp"
#include "../studio_sound.hpp"
#include "../studio_event_guard.hpp"
#include "studio_event_context.hpp"
#include "../../client/async_diagnostics.hpp"
#include <IMetaRenderer.h>
#include <IMetaRendererPostScene.h>
#include <IMetaRendererStudioStain.h>
#include <IMetaRendererStudioEnchant.h>
#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <unordered_set>

namespace csol::client
{
namespace
{
StudioEventRepeatGuard studioEventGuard;
IMetaRenderer* renderer{};
IMetaRendererPostScene* postRenderer{};
const MetaRendererPostSceneFrame* postFrame{};
void DrawOwnedWorld(const MetaRendererPostSceneFrame& frame) noexcept;
class WorldCallbacks final : public IMetaRendererPostSceneCallbacks
{
public:void DrawPostScene(const MetaRendererPostSceneFrame& frame) noexcept override { DrawOwnedWorld(frame); }
} worldCallbacks;
struct WorldDraw
{
    cl_entity_t* entity{};unsigned identity{};int frame{};bool events{};
    FBO_Container_t* target{};
    // Opaque meshes already drawn in the host opaque phase (DrawOwnedOpaque).
    bool opaqueDrawn{}, effectsOnly{};
    std::array<float,16> world{},projection{};
};
std::array<WorldDraw,256> worldDraws;
// Opaque prepass reuses captured lighting and the renderer's current target
// color space; a previous frame can belong to another target or session.
bool opaquePrepass{};std::uint64_t opaquePrepassDraws{};
HGLRC graphicsContext{};
cvar_t* colorSettings[6]{};
GLuint program{},quadVAO{},quadVBO{};
struct Uniforms { GLint world,projection,bones,uv,color,eye,light,lightColor,ambient,shade,fullbright,masked,environment,environmentAdd,gamma,lighting,flatshade,stainUv; } uniform{};
GLint contactStainCount{-1}, contactStains{-1}, cutSurface{-1};
GLint sourceMode{-1}, sourceLight{-1}, sourceToWorld{-1};
GLint enchantParams{-1}, sourceBump{-1}, sourceSelfIllum{-1};
struct State
{
    Asset* asset{};model_t* model{};int frame=-1,sequence=-1;double time=-1,start{},reviveTime{},action{};
    unsigned severed{};
    Bones bones{};std::vector<std::array<float,3>> attachments;
    std::array<float,3> lightDirection{},lightColor{};
    int ambient{},shade{},eventFrame=-1,eventRequestedFrame=-1;
    std::vector<double> sprites;std::vector<FadeState> fades;std::vector<FadeResult> results;
    BodyEffects body;
};
struct Part
{
    model_t* model{};Asset* asset{};PartsDefinition definition;
    std::vector<int> boneMap;
    State state;
    int sequence{},skin{},body{},ammo{},maximum=1;
    double start{};
    bool expanded{};
};
struct PartSet { model_t* primary{};std::array<Part,2> slots; } parts;
struct Effect
{
    const cl_entity_t* owner{};model_t* ownerModel{};model_t* sprite{};SpriteEvent rule;
    int sequence{},first{};double birth{};float angle{};std::array<float,3> position{};
};
std::unordered_map<const cl_entity_t*,State> states;
std::vector<Effect> effects;
std::unordered_set<const model_t*> failures;
struct WorldWeapon
{
    const cl_entity_t* source{};
    model_t* sourceModel{};
    model_t* weaponModel{};
    cl_entity_t entity{};
    unsigned generation{};
    int frame=-1;
    bool attached{};
};
std::array<WorldWeapon,128> worldWeapons;
unsigned worldWeaponGeneration{};
bool HostDrawsLocalHeldWeapon(const cl_entity_t* source)
{
    // Renderer supplies a clipped local body in first person. Post-scene
    // meshes do not carry its bone/near-plane clipping; preserve that path.
    return engine.GetLocalPlayer && source==engine.GetLocalPlayer() && !CameraIsThirdPerson();
}
WorldWeapon* WorldWeaponFor(const cl_entity_t* entity)
{
    // The host may also pass an unrelated engine entity. Derive only an
    // index from its address, then verify the exact member before use.
    const auto offset=reinterpret_cast<std::uintptr_t>(entity)-
        reinterpret_cast<std::uintptr_t>(&worldWeapons.front().entity);
    if(offset>=sizeof(WorldWeapon)*worldWeapons.size())return nullptr;
    auto& slot=worldWeapons[offset/sizeof(WorldWeapon)];
    return &slot.entity==entity && slot.source ? &slot : nullptr;
}
bool NetworkWorldTint(const cl_entity_t* entity,bool attached)
{
    // Host ownership boundary for the original non-viewmodel color path.
    // CSO's additional classifier fields have no equivalent in this SDK.
    return entity && !attached && !entity->player && entity!=engine.GetViewModel() &&
        entity->index>0 && engine.GetEntityByIndex && engine.GetEntityByIndex(entity->index)==entity &&
        entity->curstate.rendermode==kRenderNormal && entity->curstate.renderfx==kRenderFxNone;
}
bool LitWorldTintMaterial(const Material& material)
{
    return !(material.flags&(STUDIO_NF_CHROME|STUDIO_NF_FULLBRIGHT|32)) &&
        !material.special && material.fade<0 && !material.commonAlpha && !material.commonAdd && !material.environment;
}
std::array<float,3> WorldModelTint(const cl_entity_t* entity,const WorldWeapon* wrapper)
{
    if(!wrapper || !NetworkWorldTint(wrapper->source,wrapper->attached))return {1,1,1};
    const auto& color=entity->curstate.rendercolor;
    // client 02ACA637 skips the setter for all-zero RGB. Normal draw cleanup
    // restores white; keeping this local also prevents cross-entity leakage.
    if(!(color.r|color.g|color.b))return {1,1,1};
    return {color.r/255.f,color.g/255.f,color.b/255.f};
}
unsigned WorldIdentity(const cl_entity_t* entity)
{
    if(auto* weapon=WorldWeaponFor(entity))
    {
        if(weapon->source->model!=weapon->sourceModel || (weapon->source->curstate.effects&EF_NODRAW))return 0;
        if(!weapon->attached && weapon->source->player && HostDrawsLocalHeldWeapon(weapon->source))return 0;
        if(weapon->attached && (HostDrawsLocalHeldWeapon(weapon->source) ||
            studio.GetModelByIndex(weapon->source->curstate.weaponmodel)!=weapon->weaponModel))return 0;
        return weapon->generation;
    }
    return BeamEffectIdentity(entity);
}
int draws{},eventCount{};
int partMessages{},viewMessages{},rejectedMessages{};
std::array<PendingPresentation<PartPresentation>,2> pendingParts;
PendingPresentation<ViewPresentation> pendingView;
std::optional<ViewPresentation> viewState;
model_t* presentationModel{};
goldcraft::diagnostics::Dispatcher diagnosticIo;
double nextDiagnostic{};
cvar_t* enabled{};
cvar_t* studioWorldBatch{};
struct WorldSubmissionStats
{
    std::uint64_t assets{}, meshes{}, cameras{}, palettes{}, paletteBytes{}, materials{}, empty{};
} worldStats;
cvar_t* studioSoundDiagnostics{};
struct StudioSoundRecord
{
    unsigned long long serial{};
    const cl_entity_t* entity{};
    const model_t* model{};
    int index{},sequence{},event{},eventFrame{},renderFrame{},message{};
    float frame{},animtime{},sequencetime{},prevanimtime{},rate{};
    double time{};
    unsigned phase{};
    std::array<char,64> modelName{},options{};
};
std::array<StudioSoundRecord,128> studioSounds;
unsigned long long studioSoundSerial{},studioSoundDuplicates{};
std::array<unsigned long long,3> studioSoundCounts{};
unsigned long long ObserveStudioSound(const mstudioevent_t* event,const cl_entity_t* entity)
{
    if(!studioSoundDiagnostics || studioSoundDiagnostics->value<=0 || !event || !entity ||
        (event->event!=5004 && event->event!=5005 && event->event!=5008))return 0;
    StudioSoundRecord record{};
    record.serial=++studioSoundSerial;record.entity=entity;record.model=entity->model;
    record.index=entity->index;record.sequence=entity->curstate.sequence;record.event=event->event;
    record.eventFrame=event->frame;record.frame=entity->curstate.frame;record.animtime=entity->curstate.animtime;
    record.sequencetime=entity->latched.sequencetime;record.prevanimtime=entity->latched.prevanimtime;
    record.rate=entity->curstate.framerate;record.message=entity->curstate.messagenum;
    double old{};if(studio.GetTimes)studio.GetTimes(&record.renderFrame,&record.time,&old);
    if(entity->model)std::copy_n(entity->model->name,std::min(sizeof(entity->model->name),record.modelName.size()-1),record.modelName.begin());
    std::copy_n(event->options,record.options.size()-1,record.options.begin());
    for(const auto& previous:studioSounds)
        if(previous.serial && previous.entity==record.entity && previous.model==record.model &&
            previous.sequence==record.sequence && previous.event==record.event && previous.eventFrame==record.eventFrame &&
            previous.renderFrame==record.renderFrame && previous.animtime==record.animtime &&
            previous.sequencetime==record.sequencetime && previous.options==record.options)
        {++studioSoundDuplicates;break;}
    ++studioSoundCounts[event->event==5004?0:event->event==5005?1:2];
    studioSounds[(record.serial-1)%studioSounds.size()]=record;
    return record.serial;
}
void StudioSoundPhase(unsigned long long serial,unsigned phase)
{
    if(!serial)return;
    auto& record=studioSounds[(serial-1)%studioSounds.size()];
    if(record.serial==serial)record.phase|=phase;
}
void StudioSoundDiagnostics(std::ostream& out)
{
    const auto number=[&](double value){if(std::isfinite(value))out<<value;else out<<"null";};
    const auto string=[&](const auto& value)
    {
        out<<'"';
        for(const unsigned char character:value)
        {
            if(!character)break;
            if(character=='"' || character=='\\')out<<'\\';
            out<<(character>=32 && character<127?char(character):'?');
        }
        out<<'"';
    };
    out<<",\"studioSound\":{\"enabled\":"<<(studioSoundDiagnostics && studioSoundDiagnostics->value>0?1:0)
        <<",\"received\":"<<studioSoundSerial<<",\"sameFrameDuplicates\":"<<studioSoundDuplicates
        <<",\"suppressedEvents\":"<<studioEventGuard.Suppressed()
        <<",\"event5004\":"<<studioSoundCounts[0]<<",\"event5005\":"<<studioSoundCounts[1]
        <<",\"event5008\":"<<studioSoundCounts[2]<<",\"trace\":[";
    const auto begin=studioSoundSerial>studioSounds.size()?studioSoundSerial-studioSounds.size():0;
    for(auto serial=begin;serial<studioSoundSerial;++serial)
    {
        if(serial!=begin)out<<',';
        const auto& record=studioSounds[serial%studioSounds.size()];
        out<<"{\"serial\":"<<record.serial<<",\"entity\":"<<record.index<<",\"sequence\":"<<record.sequence
            <<",\"event\":"<<record.event<<",\"eventFrame\":"<<record.eventFrame<<",\"renderFrame\":"<<record.renderFrame
            <<",\"message\":"<<record.message<<",\"phase\":"<<record.phase<<",\"time\":";number(record.time);
        out<<",\"frame\":";number(record.frame);out<<",\"animtime\":";number(record.animtime);
        out<<",\"sequencetime\":";number(record.sequencetime);out<<",\"prevanimtime\":";number(record.prevanimtime);
        out<<",\"rate\":";number(record.rate);out<<",\"model\":";string(record.modelName);
        out<<",\"options\":";string(record.options);out<<'}';
    }
    out<<"]}";
}

bool EnsureGL()
{
    const auto current=wglGetCurrentContext();if(!current)return false;
    if(graphicsContext && graphicsContext!=current)ClearScene();
    graphicsContext=current;
    if(!glewReady){if(!wglGetCurrentContext())return false;glewExperimental=GL_TRUE;if(glewInit()!=GLEW_OK || !GLEW_VERSION_3_3)return false;glewReady=true;}
    if(!renderer)
    {
        auto module=api->GetPluginModuleHandleByBaseFileName("Renderer");
        if(!module)module=api->GetPluginModuleHandleByBaseFileName("Renderer_AVX2");
        auto factory=module?reinterpret_cast<CreateInterfaceFn>(GetProcAddress((HMODULE)module,"CreateInterface")):nullptr;
        if(factory)
        {
            renderer=static_cast<IMetaRenderer*>(factory(METARENDERER_INTERFACE_VERSION,nullptr));
            postRenderer=static_cast<IMetaRendererPostScene*>(factory(METARENDERER_POST_SCENE_INTERFACE_VERSION,nullptr));
            if(postRenderer && !postRenderer->RegisterPostSceneCallbacks(&worldCallbacks))postRenderer=nullptr;
        }
    }
    return true;
}
GLuint Compile(GLenum type,const char* text)
{
    const auto shader=glCreateShader(type);glShaderSource(shader,1,&text,nullptr);glCompileShader(shader);GLint ok{};glGetShaderiv(shader,GL_COMPILE_STATUS,&ok);
    if(!ok){char log[4096]{};glGetShaderInfoLog(shader,sizeof(log),nullptr,log);glDeleteShader(shader);throw std::runtime_error(log);}return shader;
}
void Program()
{
    if(program)return;
    const char* vs=R"(#version 330 core
layout(location=0) in vec3 position;
layout(location=1) in vec3 normal;
layout(location=2) in vec2 texcoord;
layout(location=3) in ivec2 bone;
layout(location=4) in vec4 extra[6];
uniform vec4 bones[384];uniform mat4 world,projection;uniform vec4 uvTransform;
out vec3 worldPosition,worldNormal;out vec2 uv;
vec3 pointAt(int p, vec4 v) {
    return vec3(dot(v,bones[p]),dot(v,bones[p+1]),dot(v,bones[p+2]));
}
void influence(vec4 a, vec4 b, vec3 primary, vec3 direction) {
    if(b.w<=0.0)return;
    int j=int(b.z)*3;
    worldPosition+=b.w*(pointAt(j,vec4(a.xyz,1))-primary);
    worldNormal+=b.w*(pointAt(j,vec4(a.w,b.xy,0))-direction);
}
void main(){
    int p=bone.x*3, n=bone.y<0?p:bone.y*3;
    vec3 primary=pointAt(p,vec4(position,1));
    vec3 direction=pointAt(n,vec4(normal,0));
    worldPosition=primary;
    worldNormal=direction;
    if(bone.y<0) {
        influence(extra[0],extra[1],primary,direction);
        influence(extra[2],extra[3],primary,direction);
        influence(extra[4],extra[5],primary,direction);
    }
    worldNormal=normalize(worldNormal);
uv=texcoord*uvTransform.xy+uvTransform.zw;gl_Position=projection*world*vec4(worldPosition,1);}
)";
    const auto fs = std::string("#version 330 core\n") + goldcraft::studio_stain::Shader + goldcraft::studio_enchant::Shader + R"(
in vec3 worldPosition,worldNormal;in vec2 uv;out vec4 outputColor;
uniform sampler2D sourceExponent,sourceWarp;
uniform mat3 sourceToWorld;
uniform int sourceMode;
uniform vec4 sourceLight[6];
uniform bool sourceBump,sourceSelfIllum;
uniform sampler2D diffuse,stainTexture,sourceNormals;uniform samplerCube environmentMap;
uniform samplerCube environmentMap;uniform vec4 color,stainUvTransform;
uniform vec3 eye,light,lightColor;uniform float ambient,shade,environmentAdd;
uniform vec4 gammaSettings; // display gamma, texture gamma, light gamma, gamma blending
uniform vec2 lightingSettings; // brightness, lambert
uniform bool fullbright,masked,environment,flatshade;
uniform int cutSurface;
void main(){
if (cutSurface==2) {
    float wave=sin(uv.y*3.7+uv.x*2.0);
    float ripple=sin(uv.y*7.6-uv.x*5.3+wave)*sin(uv.y*4.8+uv.x*12.0);
    float edge=abs(uv.x+.13*wave)+.21*ripple;
    float sheen=1.0-smoothstep(.0,.22,abs(uv.x+.32+.14*wave+.09*ripple));
    vec3 blood=mix(vec3(.50,.013,.009),vec3(.72,.034,.019),.5+.5*wave);
    blood*=1.0+.21*ripple;
    blood+=vec3(.23,.125,.10)*sheen*(.55+.45*sin(uv.y*3.4));
    float alpha=.96*(1.0-smoothstep(.54,.99,edge));
    outputColor=vec4(gammaSettings.w>0.5?blood:pow(blood,vec3(2.2)),alpha);
    return;
}
if (cutSurface==1) {
    float radius=uv.x;
    float fiber=sin(uv.y*31.0+radius*6.0)*sin(radius*38.0-uv.y*17.0);
    float core=1.0-smoothstep(.09,.19,radius+.035*fiber);
    vec3 flesh=mix(vec3(.53,.075,.047),vec3(.16,.012,.016),radius);
    flesh=mix(flesh,vec3(.76,.53,.34),core);
    float intensity=clamp((ambient+shade*.55)/165.0,.42,1.0);
    vec3 tissue=flesh*(1.0+.21*fiber)*intensity;
    outputColor=vec4(gammaSettings.w>0.5?tissue:pow(tissue,vec3(2.2)),1);
    return;
}
vec4 tex=texture(diffuse,uv);if(masked && tex.a<0.5)discard;
vec3 rgb=tex.rgb;
vec3 surfaceNormal=normalize(worldNormal);
vec3 reflection=vec3(0);
vec4 map=vec4(.5,.5,1,1);
if(sourceBump) {
    vec3 dpdx=dFdx(worldPosition), dpdy=dFdy(worldPosition);
    vec2 du=dFdx(uv), dv=dFdy(uv);
    vec3 tx=cross(dpdy,surfaceNormal), ty=cross(surfaceNormal,dpdx);
    vec3 tangent=tx*du.x + ty*dv.x, bitangent=tx*du.y + ty*dv.y;
    float scale=inversesqrt(max(max(dot(tangent,tangent),dot(bitangent,bitangent)),1e-12));
    map=texture(sourceNormals,uv);
    vec3 n=map.xyz*2.0-1.0;
    surfaceNormal=normalize((tangent*n.x + bitangent*n.y)*scale+surfaceNormal*n.z);
    if(sourceMode==0){
        vec3 v=normalize(eye-worldPosition);
        float rim=1.0-abs(dot(surfaceNormal,v));
        float spec=max(dot(reflect(light,surfaceNormal),v),0.0);
        reflection=lightColor*map.a*(0.14*spec+0.23*rim*rim);
    }
}
if(environment && sourceMode==0){vec3 r=reflect(worldPosition-eye,normalize(worldNormal));r.z=-r.z;rgb=(rgb+environmentAdd)*texture(environmentMap,r).rgb;}
float enchantCoverage=1.0;
if(stainUvTransform.x!=0.0){
    vec2 p=uv*stainUvTransform.xy+stainUvTransform.zw;
    vec4 blood=texture(stainTexture,p);
    rgb=mix(rgb,blood.rgb*(0.78+0.28*rgb),blood.a);
    enchantCoverage-=.35*blood.a;
}
if(gcContactCount>0 && !fullbright){
    float coverage=StudioContactStain(worldPosition,normalize(worldNormal));
    rgb=MixStudioContactStain(rgb,coverage);
}
float exponent=gammaSettings.w>0.5?1.0/gammaSettings.x:1.0;
rgb=pow(max(rgb,vec3(0)),vec3(gammaSettings.y*exponent));
vec3 studioLight=vec3(1);
if(!fullbright){float cosine=dot(surfaceNormal,light);float illumination=ambient+shade;
if(flatshade)illumination=ambient+shade*0.8;
else {cosine=(cosine+lightingSettings.y-1.0)/lightingSettings.y;if(cosine>0.0)illumination-=shade*cosine;}
float brightness=lightingSettings.x;float threshold=brightness<=0.0?0.125:brightness>1.0?0.05:0.125-brightness*brightness*0.075;
float lv=pow(clamp(illumination/255.0,0.0,1.0),gammaSettings.z);if(brightness>1.0)lv*=brightness;
lv=lv>threshold?0.125+(lv-threshold)/(1.0-threshold)*0.875:lv/threshold*0.125;
studioLight=max(lightColor*lv,vec3(0));
if(sourceSelfIllum)studioLight=mix(studioLight,vec3(1),tex.a);}
if (sourceMode != 0 && !fullbright) {
    vec4 spec = sourceLight[0], fresnel = sourceLight[1], tint = sourceLight[2];
    vec4 env = sourceLight[3], emission = sourceLight[4];
    int flags = int(tint.w);
    vec3 V = normalize(eye-worldPosition);
    vec3 L = -light * inversesqrt(max(dot(light,light),1e-8));
    float nl = dot(surfaceNormal,L);
    float edge = 1.0-clamp(dot(surfaceNormal,V),0.0,1.0);
    float facing = edge*edge;
    float f = mix(mix(fresnel.x,fresnel.y,min(2.0*facing,1.0)),fresnel.z,max(2.0*facing-1.0,0.0));
    float direct = max(nl,0.0);
    float halfLambert = clamp(0.5+0.5*nl,0.0,1.0);
    vec3 diffuseTerm = vec3((flags&32)!=0 ? halfLambert*halfLambert : direct);
    if ((sourceMode&4)!=0)
        diffuseTerm = texture(sourceWarp,vec2(halfLambert,0.5)).rgb * 2.0;
    diffuseTerm = pow(max(diffuseTerm,vec3(0.0)),vec3(max(spec.z,0.001)));
    vec3 irradiance = max(lightColor,vec3(0.0));
    vec3 sunlight = irradiance * (shade/255.0);
    studioLight = irradiance*(ambient/255.0) + sunlight*diffuseTerm;
    vec3 exponentTex = vec3(0,1,1);
    float power = spec.x;
    if ((sourceMode&2)!=0) {
        exponentTex = texture(sourceExponent,uv).rgb;
        power = 1.0 + exponentTex.r*emission.w;
    }
    float mask = map.a;
    if ((flags&1)!=0) mask = tex.a;
    if ((flags&2)!=0) mask = dot(tex.rgb,vec3(.299,.587,.114));
    if ((flags&64)!=0) mask = 1.0-mask;
    vec3 shine = tint.rgb;
    if ((flags&4)!=0) shine *= mix(vec3(1.0),tex.rgb,exponentTex.g);
    float lobe = pow(max(dot(reflect(-L,surfaceNormal),V),0.0),max(power,.001));
    reflection = sunlight * direct * lobe * mask * f * spec.y * shine;
    reflection += irradiance * pow(edge,max(.001,spec.w)) * fresnel.w * exponentTex.b;
    if (environment) {
        vec3 r = reflect(-V,surfaceNormal);
        if ((sourceMode&8)!=0) r = sourceToWorld*r;
        r.z=-r.z;
        float amount = (flags&8)!=0 ? map.a : 1.0;
        if ((flags&128)!=0) {
            vec3 curve = sourceLight[5].xyz;
            float weight = mix(curve.x,curve.y,pow(edge,max(curve.z,0.001)));
            amount *= mix(1.0,weight,clamp(env.w,0.0,1.0));
        } else if ((flags&16)!=0) {
            amount *= mix(1.0,f,clamp(env.w,0.0,1.0));
        }
        vec3 sky = pow(texture(environmentMap,r).rgb,vec3(gammaSettings.y));
        reflection += sky*env.rgb*amount;
    }
    if (sourceSelfIllum) studioLight=mix(studioLight,emission.rgb,tex.a);
    reflection = pow(max(reflection,vec3(0.0)),vec3(exponent));
}
if(!fullbright)rgb*=pow(studioLight,vec3(exponent));
vec3 modulation=gammaSettings.w>0.5?color.rgb:pow(max(color.rgb,vec3(0)),vec3(gammaSettings.x));
rgb*=modulation;
if(gcEnchantParams.w>.001){
    vec3 glow=enchantCoverage*ComputeMinecraftEnchantGlint(uv,worldPosition,worldNormal,eye);
    if(gammaSettings.w<=0.5)glow=pow(glow,vec3(gammaSettings.x));
    rgb=BlendStudioEnchant(rgb,glow);
}
outputColor=vec4(rgb+reflection,tex.a*color.a);}
)";
    const auto vertex=Compile(GL_VERTEX_SHADER,vs);GLuint fragment{};
    try {fragment=Compile(GL_FRAGMENT_SHADER,fs.c_str());}catch(...){glDeleteShader(vertex);throw;}
    program=glCreateProgram();glAttachShader(program,vertex);glAttachShader(program,fragment);glLinkProgram(program);glDeleteShader(vertex);glDeleteShader(fragment);
    GLint ok{};glGetProgramiv(program,GL_LINK_STATUS,&ok);if(!ok){char log[4096]{};glGetProgramInfoLog(program,sizeof(log),nullptr,log);glDeleteProgram(program);program=0;throw std::runtime_error(log);}
    auto location=[](const char* name){return glGetUniformLocation(program,name);};
    uniform={location("world"),location("projection"),location("bones"),location("uvTransform"),location("color"),location("eye"),location("light"),location("lightColor"),location("ambient"),location("shade"),location("fullbright"),location("masked"),location("environment"),location("environmentAdd"),location("gammaSettings"),location("lightingSettings"),location("flatshade"),location("stainUvTransform")};
    cutSurface=location("cutSurface");
    contactStainCount=location("gcContactCount");contactStains=location("gcContactStains");
    glUseProgram(program);glUniform1i(location("diffuse"),0);glUniform1i(location("environmentMap"),1);
    glUniform1i(location("stainTexture"),MetaRendererStudioStainTextureUnit);
    sourceMode=location("sourceMode");
    sourceLight=location("sourceLight[0]");
    sourceToWorld=location("sourceToWorld");
    glUniform1i(location("sourceExponent"),5);
    glUniform1i(location("sourceWarp"),6);
    sourceBump=location("sourceBump");
    sourceSelfIllum=location("sourceSelfIllum");
    glUniform1i(location("sourceNormals"),4);
    enchantParams=location("gcEnchant[0]");
    glUniform1i(location("studioEnchantTex"),MetaRendererStudioEnchantTextureUnit);
    glGenVertexArrays(1,&quadVAO);glGenBuffers(1,&quadVBO);glBindVertexArray(quadVAO);glBindBuffer(GL_ARRAY_BUFFER,quadVBO);glBufferData(GL_ARRAY_BUFFER,6*sizeof(Vertex),nullptr,GL_STREAM_DRAW);
    for(int i=0;i<3;++i){glEnableVertexAttribArray(i);glVertexAttribPointer(i,i==2?2:3,GL_FLOAT,GL_FALSE,sizeof(Vertex),(void*)(size_t(i)*12));}
    glEnableVertexAttribArray(3);glVertexAttribIPointer(3,2,GL_INT,sizeof(Vertex),(void*)offsetof(Vertex,bone));
}
void Camera()
{
    glUseProgram(program);
    if(!colorSettings[0]){const char* names[]{"gamma","texgamma","lightgamma","r_gamma_blend","brightness","lambert"};for(int i=0;i<6;++i)colorSettings[i]=engine.pfnGetCvarPointer(names[i]);}
    auto setting=[](int index,float fallback){const auto* v=colorSettings[index];return v && std::isfinite(v->value)?v->value:fallback;};
    const bool gammaSpace=opaquePrepass && renderer ? renderer->IsDrawGammaBlendEnabled() : (!renderer || setting(3,1)>0);
    glUniform4f(uniform.gamma,std::max(.1f,setting(0,2.2f)),std::max(.1f,setting(1,2.f)),std::max(.1f,setting(2,2.5f)),gammaSpace?1.f:0.f);
    glUniform2f(uniform.lighting,std::max(0.f,setting(4,0)),std::max(1.f,setting(5,1.5f)));
    if(postFrame)
    {
        glUniformMatrix4fv(uniform.world,1,GL_FALSE,postFrame->world_matrix);glUniformMatrix4fv(uniform.projection,1,GL_FALSE,postFrame->projection_matrix);
        glUniform4f(uniform.gamma,std::max(.1f,setting(0,2.2f)),std::max(.1f,setting(1,2.f)),std::max(.1f,setting(2,2.5f)),postFrame->flags&META_POST_SCENE_GAMMA?1.f:0.f);
    }
    else if(renderer){glUniformMatrix4fv(uniform.world,1,GL_FALSE,renderer->GetWorldMatrix());glUniformMatrix4fv(uniform.projection,1,GL_FALSE,renderer->GetProjectionMatrix());}
    else {float w[16],p[16];glGetFloatv(GL_MODELVIEW_MATRIX,w);glGetFloatv(GL_PROJECTION_MATRIX,p);glUniformMatrix4fv(uniform.world,1,GL_FALSE,w);glUniformMatrix4fv(uniform.projection,1,GL_FALSE,p);}
    glUniform3fv(uniform.eye,1,postFrame?postFrame->inverse_world_matrix+12:view.vieworg);
}
float Frame(const cl_entity_t* ent,const mstudioseqdesc_t& seq,double time)
{
    double frame=seq.numframes>1?ent->curstate.frame*(seq.numframes-1)/256.0:0;
    if(time>=ent->curstate.animtime)frame+=(time-ent->curstate.animtime)*ent->curstate.framerate*seq.fps;
    if(seq.flags&STUDIO_LOOPING){if(seq.numframes>1)frame-=std::floor(frame/(seq.numframes-1))*(seq.numframes-1);}
    else frame=std::clamp(frame,0.0,std::max(0.0,seq.numframes-1.001));return float(frame);
}
State& Capture(cl_entity_t* ent,Asset& asset,State* supplied=nullptr)
{
    int frame{};double time{},old{};studio.GetTimes(&frame,&time,&old);
    auto& state=supplied?*supplied:states[ent];
    if(state.asset!=&asset || time<state.time || state.frame+2<frame)
    {
        state={};state.asset=&asset;state.model=ent->model;state.body.Reset(asset.profile);
        state.sprites.resize(asset.sprites.size());state.fades.resize(asset.config.Fades.size());state.results.resize(state.fades.size());state.attachments.resize(asset.Header().numattachments);
    }
    memcpy(state.bones.data(),studio.StudioGetBoneTransform(),asset.Header().numbones*sizeof(state.bones[0]));
    if(BeamEffectIdentity(ent) && ent->curstate.scale>0 && ent->curstate.scale!=1)
        for(int bone=0;bone<asset.Header().numbones;++bone)for(int axis=0;axis<3;++axis)
        {
            for(int n=0;n<3;++n)state.bones[bone][axis][n]*=ent->curstate.scale;
            state.bones[bone][axis][3]=ent->origin[axis]+(state.bones[bone][axis][3]-ent->origin[axis])*ent->curstate.scale;
        }
    const auto& h=asset.Header();auto attachments=asset.Data<mstudioattachment_t>(h.attachmentindex,h.numattachments);
    for(size_t i=0;i<attachments.size();++i)
    {
        const auto& a=attachments[i];if(a.bone<0 || a.bone>=h.numbones)throw std::runtime_error("invalid attachment bone");
        for(int axis=0;axis<3;++axis){const auto& m=state.bones[a.bone][axis];state.attachments[i][axis]=a.org[0]*m[0]+a.org[1]*m[1]+a.org[2]*m[2]+m[3];}
        if(i<4)memcpy(ent->attachment[i],state.attachments[i].data(),12);
    }
    if(state.frame==frame)return state;
    const int sequence=ent->curstate.sequence;const double delta=state.time<0?0:std::max(0.,time-state.time);
    const double action=std::max(0.,time-ent->curstate.animtime);
    if(state.sequence!=sequence || state.start!=ent->curstate.animtime)
    {
        if(state.sequence<0 || sequence==state.sequence || sequence/6!=state.sequence/6 || sequence%6==2 || state.sequence%6==1 || state.sequence>=12)state.reviveTime=action;
        else if(state.sequence%6==2)state.reviveTime=std::max(0.,state.action-1.)+action;
        else state.reviveTime+=delta;
    }
    else state.reviveTime+=delta;
    state.time=time;state.frame=frame;state.sequence=sequence;state.start=ent->curstate.animtime;state.action=action;
    state.body.Time=time;state.body.Update(sequence,float(time));
    if(sequence<0 || sequence>=h.numseq)return state;
    const auto& seq=asset.Data<mstudioseqdesc_t>(h.seqindex,h.numseq)[sequence];const float modelFrame=Frame(ent,seq,time);
    for(size_t i=0;i<asset.config.Sprites.size();++i)
    {
        const auto& binding=asset.config.Sprites[i];if(!asset.sprites[i] || sequence>=binding.Rules.size())continue;
        const auto& rule=binding.Rules[sequence];if(rule.Sequence<0)continue;
        state.sprites[i]=AdvanceSpriteFrame(rule,binding.FPS,asset.sprites[i]->numframes,state.sprites[i],delta,modelFrame);
    }
    for(size_t i=0;i<state.fades.size();++i)
    {
        state.fades[i].BeginFrame();state.results[i]={};
        if(const auto* rule=asset.config.Fades[i].Rule(sequence))state.results[i]=EvaluateFade(*rule,modelFrame,seq.fps,seq.numframes,ent->curstate.framerate,state.fades[i].Completed);
    }
    return state;
}
GLuint SpriteTexture(const Asset& asset,const Material& material,const State& state,int sequence,GLuint base)
{
    if(material.sprite<0)return base;
    const auto& binding=asset.config.Sprites[material.sprite];
    auto* sprite=asset.sprites[material.sprite];
    if(!sprite || sequence<0 || sequence>=binding.Rules.size() || binding.Rules[sequence].Sequence<0)return base;
    const int index=SpriteFrameIndex(state.sprites[material.sprite],sprite->numframes);
    auto* frame=SpriteFrameAt(sprite,index,state.time);
    return frame?frame->texture:base;
}

bool DrawPlayerSkins(const Asset& asset,int sequence,const State* state,void (*drawStudio)())
{
    if(!drawStudio || asset.playerSkinOverrides.empty())return false;
    auto* header=static_cast<studiohdr_t*>(currentStudioHeader);
    if(!header || header->numtextures!=asset.materials.size() ||
        header->textureindex!=asset.Header().textureindex || header->textureindex<int(sizeof(*header)) ||
        header->textureindex>header->length-int(sizeof(mstudiotexture_t))*header->numtextures)return false;
    auto* skins=reinterpret_cast<mstudiotexture_t*>(reinterpret_cast<byte*>(header)+header->textureindex);
    // A shared header may be visited for another character or pass immediately.
    // Save only touched slots on this call's stack, including on nested draws.
    struct Saved {mstudiotexture_t* skin;int index,width,height,flags;};
    struct Restore {
        std::array<Saved,MAXSTUDIOSKINS> saved;
        size_t count{};
        ~Restore(){while(count){const auto& s=saved[--count];
            s.skin->index=s.index;s.skin->width=s.width;s.skin->height=s.height;s.skin->flags=s.flags;}}
    } restore;
    for(int i:asset.playerSkinOverrides){
        auto& skin=skins[i];const auto& m=asset.materials[i];
        restore.saved[restore.count++]={&skin,skin.index,skin.width,skin.height,skin.flags};
        GLuint texture=m.externalTexture?m.texture:skin.index;
        skin.index=state?SpriteTexture(asset,m,*state,sequence,texture):texture;
        skin.width=m.width;skin.height=m.height;
        // Renderer enginedef.h: additive, fullbright and double-sided. Additive
        // meshes skip the spotlight depth pass and blend GL_ONE/GL_ONE in color.
        if(m.special)skin.flags|=0x20|STUDIO_NF_FULLBRIGHT|0x10000;
    }
    drawStudio();
    return true;
}
void LoadParts(cl_entity_t* entity,Asset& primary)
{
    if(parts.primary==entity->model)return;
    parts={};parts.primary=entity->model;
    const auto& h=primary.Header();const auto mainBones=primary.Data<mstudiobone_t>(h.boneindex,h.numbones);
    auto check=[](const Asset& asset,const std::vector<std::string>& actions)
    {
        const auto& header=asset.Header();if(header.numseq!=actions.size())return false;
        const auto sequences=asset.Data<mstudioseqdesc_t>(header.seqindex,header.numseq);
        for(size_t i=0;i<actions.size();++i)if(Name(sequences[i].label)!=actions[i])return false;return true;
    };
    for(int slot=0;slot<2;++slot)
    {
        const auto definition=PartsProfile(primary.name,slot);if(definition.Actions.empty())continue;
        if(!check(primary,definition.PrimaryActions))throw std::runtime_error("primary actions do not match companion profile");
        std::string name=primary.name.substr(0,primary.name.size()-4)+"_parts";
        if(definition.Behavior!=PartsBehavior::Standard)name+=slot==0?"01":"02";name+=".mdl";
        auto* model=LoadEngineModel(name.c_str());if(!model)throw std::runtime_error("missing companion: "+name);
        auto* asset=GetAsset(model);if(!asset || !check(*asset,definition.Actions))throw std::runtime_error("companion actions do not match profile: "+name);
        const auto& partHeader=asset->Header();const auto bones=asset->Data<mstudiobone_t>(partHeader.boneindex,partHeader.numbones);
        auto& part=parts.slots[slot];part.boneMap.resize(bones.size(),-1);
        for(size_t i=0;i<bones.size();++i)
        {
            if(bones[i].parent>=int(i) || bones[i].parent<-1)throw std::runtime_error("invalid companion bone hierarchy");
            for(size_t j=0;j<mainBones.size();++j)if(_stricmp(Name(bones[i].name).c_str(),Name(mainBones[j].name).c_str())==0){part.boneMap[i]=int(j);break;}
            if(bones[i].parent<0 && (part.boneMap[i]<0 || mainBones[part.boneMap[i]].parent>=0))throw std::runtime_error("unmatched companion root bone");
        }
        EnsureGeometry(*asset);part.model=model;part.asset=asset;part.definition=definition;part.start=engine.GetClientTime();
    }
}
struct WorldSubmission;
void DrawAsset(cl_entity_t* ent,Asset& asset,State& state,int onlyPass=-1,WorldSubmission* submission=nullptr);
void DrawParts(cl_entity_t* entity,Asset& primary,const State& parent,int (*original)(int))
{
    LoadParts(entity,primary);
    // Reception uses GetClientTime. StudioGetTimes can lag that clock during
    // drawing, which would falsely classify a new message as a time rollback.
    const double messageTime=engine.GetClientTime();
    for(size_t slot=0;slot<parts.slots.size();++slot)
    {
        auto& pending=pendingParts[slot];auto& part=parts.slots[slot];
        if(!pending.Value)continue;
        const auto index=pending.Value->Model;
        if(studio.GetModelByIndex(int(index))!=entity->model)
        {pending.Take(0,messageTime);continue;}
        if(auto message=pending.Take(index,messageTime))
        {
            if(!part.asset || message->Sequence>=part.asset->Header().numseq || message->Skin>=part.asset->Header().numskinfamilies){++rejectedMessages;continue;}
            part.sequence=message->Sequence;part.skin=message->Skin;part.body=message->Body;
            part.ammo=message->Ammo;part.maximum=message->Maximum;part.expanded=(message->Flags&1)!=0;part.start=parent.time;
        }
    }
    const cl_entity_t saved=*entity;Bones savedLights{};memcpy(savedLights.data(),studio.StudioGetLightTransform(),sizeof(Bones));
    struct Restore
    {
        cl_entity_t* entity;const cl_entity_t& saved;const Bones& bones;const Bones& lights;
        ~Restore(){*entity=saved;studio.StudioSetHeader(studio.Mod_Extradata(saved.model));studio.SetRenderModel(saved.model);memcpy(studio.StudioGetBoneTransform(),bones.data(),sizeof(Bones));memcpy(studio.StudioGetLightTransform(),lights.data(),sizeof(Bones));}
    } restore{entity,saved,parent.bones,savedLights};
    for(auto& part:parts.slots)
    {
        if(!part.model)continue;int sequence=part.sequence;double phase=std::max(0.,parent.time-part.start);
        if(part.definition.Behavior==PartsBehavior::AmmoGauge && sequence==1 && phase>1.){sequence=0;phase-=1.;}
        if(part.definition.Behavior==PartsBehavior::AmmoState && sequence==4 && phase>1.){sequence=part.expanded?2:3;phase-=1.;}
        const double transition=sequence==1?part.definition.OpenSeconds:sequence==3?part.definition.CloseSeconds:0;
        if(transition>0 && (part.definition.InclusiveTimer?phase>=transition:phase>transition)){sequence=sequence==1?2:0;phase-=transition;}
        *entity=saved;entity->model=part.model;entity->curstate.sequence=sequence;entity->curstate.body=part.body;
        entity->curstate.skin=part.definition.FollowSkin?saved.curstate.skin:part.definition.ActiveSkin?(sequence==2?1:0):part.skin;
        entity->curstate.frame=0;entity->curstate.framerate=1;entity->curstate.animtime=float(parent.time-phase);
        entity->latched.prevsequence=sequence;entity->latched.prevframe=0;entity->latched.sequencetime=0;
        const auto& h=part.asset->Header();
        if(part.definition.Behavior==PartsBehavior::AmmoGauge && sequence==0)
        {
            const int frame=int(66.f/std::max(1,part.maximum)*std::clamp(part.ammo,0,std::max(1,part.maximum)));
            const auto& seq=part.asset->Data<mstudioseqdesc_t>(h.seqindex,h.numseq)[sequence];
            entity->curstate.frame=seq.numframes>1?frame*256.f/(seq.numframes-1):0;entity->curstate.framerate=0;
        }
        if(!original(0))continue;
        Bones local{};memcpy(local.data(),studio.StudioGetBoneTransform(),sizeof(Bones));Bones merged=local;
        const auto bones=part.asset->Data<mstudiobone_t>(h.boneindex,h.numbones);
        for(int i=0;i<h.numbones;++i)
        {
            if(part.boneMap[i]>=0){merged[i]=parent.bones[part.boneMap[i]];continue;}
            const int p=bones[i].parent;if(p<0)continue;
            // Recover child-local transform from the original orthonormal parent,
            // then concatenate with the parent already merged by bone name.
            float relative[3][4]{};
            for(int a=0;a<3;++a)for(int b=0;b<4;++b)for(int k=0;k<3;++k)
                relative[a][b]+=local[p][k][a]*(local[i][k][b]-(b==3?local[p][k][3]:0));
            for(int a=0;a<3;++a)for(int b=0;b<4;++b)
            {merged[i][a][b]=b==3?merged[p][a][3]:0;for(int k=0;k<3;++k)merged[i][a][b]+=merged[p][a][k]*relative[k][b];}
        }
        memcpy(studio.StudioGetBoneTransform(),merged.data(),sizeof(Bones));
        auto& state=Capture(entity,*part.asset,&part.state);DrawAsset(entity,*part.asset,state);
    }
}
int PartMessage(const char* name,int size,void* data)
{
    const auto message=data && size>0?ParsePartPresentation({(const uint8_t*)data,size_t(size)}):std::nullopt;
    if(!message){++rejectedMessages;return 0;}
    pendingParts[message->Slot].Set(*message,engine.GetClientTime());++partMessages;return 1;
}
int ViewMessage(const char*,int size,void* data)
{
    const auto message=data && size>0?ParseViewPresentation({(const uint8_t*)data,size_t(size)}):std::nullopt;
    if(!message){++rejectedMessages;return 0;}
    pendingView.Set(*message,engine.GetClientTime());++viewMessages;return 1;
}
void Blending(Blend blend)
{
    GLState::Enable(GL_BLEND,blend!=Blend::Opaque && blend!=Blend::Masked);glBlendEquation(GL_FUNC_ADD);
    if(blend==Blend::Add)glBlendFunc(GL_ONE,GL_ONE);
    else if(blend==Blend::AddAlpha)glBlendFunc(GL_SRC_ALPHA,GL_ONE);
    else glBlendFunc(GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA);
}
// Owned by one opaque or post-scene pass. Never reuse a previous target's
// projection, color space, or GL bindings after an external callback.
struct WorldSubmission
{
    bool cameraReady{}, materialReady{};
    GLuint vao{}, diffuse{}, cube{};
    Blend blend{};
    bool depth{}, cull{}, fullbright{}, masked{}, flatshade{};
    float environmentAdd{};
    std::array<float,4> uv{}, color{};

    void Invalidate() { cameraReady = materialReady = false; }

    void Begin()
    {
        if (cameraReady) return;
        Camera();
        ++worldStats.cameras;
        glEnable(GL_DEPTH_TEST);
        glCullFace(GL_FRONT);
        cameraReady = true;
    }

    void MaterialState(GLuint geometry, GLuint texture, const Material& material,
        const MaterialDraw& draw, bool writesDepth, bool culls, const std::array<float,4>& mapping)
    {
        const bool first = !materialReady;
        if (first || vao != geometry) glBindVertexArray(vao = geometry);
        if (first || blend != draw.blend) Blending(blend = draw.blend);
        if (first || depth != writesDepth) glDepthMask(depth = writesDepth);
        if (first || cull != culls) GLState::Enable(GL_CULL_FACE, cull = culls);
        if (first || diffuse != texture)
        {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, diffuse = texture);
            ++worldStats.materials;
        }
        if (first || cube != material.environment)
        {
            glActiveTexture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_CUBE_MAP, cube = material.environment);
            glActiveTexture(GL_TEXTURE0);
            glUniform1i(uniform.environment, cube != 0);
        }
        // Compare float bits so a change in signed zero is observable.
        if (first || std::memcmp(uv.data(),mapping.data(),sizeof(uv)))
        {
            uv = mapping;
            glUniform4fv(uniform.uv,1,uv.data());
        }
        if (first || std::memcmp(color.data(),draw.color.data(),sizeof(color)))
        {
            color = draw.color;
            glUniform4fv(uniform.color,1,color.data());
        }
        if (first || fullbright != draw.fullbright) glUniform1i(uniform.fullbright, fullbright = draw.fullbright);
        if (first || masked != draw.masked) glUniform1i(uniform.masked, masked = draw.masked);
        const bool flat = (material.flags & STUDIO_NF_FLATSHADE) != 0;
        if (first || flatshade != flat) glUniform1i(uniform.flatshade, flatshade = flat);
        if (first || std::memcmp(&environmentAdd,&material.environmentAdd,sizeof(float)))
            glUniform1f(uniform.environmentAdd, environmentAdd = material.environmentAdd);
        materialReady = true;
    }
};

Bones::value_type ViewPose(const SourceView::Sample& a, const SourceView::Sample& b, float t)
{
    float dot = 0;
    for (int i = 0; i < 4; ++i) dot += a.rotation[i] * b.rotation[i];
    const float weight = dot < 0 ? -t : t;
    std::array<float,4> q;
    float length = 0;
    for (int i = 0; i < 4; ++i)
    {
        q[i] = (1-t)*a.rotation[i] + weight*b.rotation[i];
        length += q[i]*q[i];
    }
    const auto [x,y,z,w] = q;
    const float s = 2.f/length;
    Bones::value_type local{{
        {1-s*(y*y+z*z), s*(x*y-z*w), s*(x*z+y*w)},
        {s*(x*y+z*w), 1-s*(x*x+z*z), s*(y*z-x*w)},
        {s*(x*z-y*w), s*(y*z+x*w), 1-s*(x*x+y*y)}
    }};
    for (int i = 0; i < 3; ++i) local[i][3] = a.position[i] + t*(b.position[i]-a.position[i]);
    return local;
}

void UploadView(const SourceView& rig, const State& state)
{
    const auto& idle = rig.sequences[rig.idle];
    const auto& action = unsigned(state.sequence) < rig.sequences.size() ? rig.sequences[state.sequence] : idle;
    double seconds = std::isfinite(state.action) ? state.action : 0;
    const auto* clip = &action;
    if (action.keys.empty() || seconds * action.fps > action.frames-1)
    {
        if (!action.keys.empty()) seconds -= (action.frames-1) / double(action.fps);
        clip = &idle;
    }
    const auto count = rig.parents.size();
    const double sample = std::fmod(seconds * clip->fps, double(std::max(1,clip->frames-1)));
    const int frame = int(sample);
    const float t = float(sample-frame);
    const auto* first = clip->keys.data() + frame*count;
    const auto* second = clip->frames > 1 ? first + count : first;
    Bones palette;
    for (size_t i = 0; i < count; ++i)
    {
        const auto local = ViewPose(first[i],second[i],t);
        auto& matrix = palette[i];
        const int parent = rig.parents[i];
        if (parent < 0)
        {
            matrix = local;
            continue;
        }
        for (int row = 0; row < 3; ++row)
        {
            const auto& p = palette[parent][row];
            for (int axis = 0; axis < 4; ++axis)
                matrix[row][axis] = p[0]*local[0][axis] + p[1]*local[1][axis] + p[2]*local[2][axis];
            matrix[row][3] += p[3];
        }
    }
    glUniform4fv(uniform.bones,GLsizei(count*3),palette[0][0].data());
    // Source view space is X forward, Y left, Z up. The view FOV is specified at 4:3.
    const float aspect = float(std::max(1,view.viewport[2])) / float(std::max(1,view.viewport[3]));
    const float camera[]{0,0,-1,0, -1,0,0,0, 0,1,0,0, 0,0,0,1};
    const float projection[]{rig.focal/aspect,0,0,0, 0,rig.focal,0,0, 0,0,-1,-1, 0,0,-2,0};
    glUniformMatrix4fv(uniform.world,1,GL_FALSE,camera);
    glUniformMatrix4fv(uniform.projection,1,GL_FALSE,projection);
}

void DrawAsset(cl_entity_t* ent,Asset& asset,State& state,int onlyPass,WorldSubmission* submission)
{
    const auto& h=asset.Header();
    const bool world = postFrame || opaquePrepass;
    const bool viewModel = ent == engine.GetViewModel();
    if (world) ++worldStats.assets;
    const auto* wrapper=WorldWeaponFor(ent);
    const auto modelTint=WorldModelTint(ent,wrapper);
    const auto* surfaceEntity = wrapper ? wrapper->source : ent;
    const auto stain = BodyStainForModel(surfaceEntity, ent->model);
    const auto* enchant = ammoEnchantVisible && (viewModel || surfaceEntity->player)
        ? AmmoEnchantForModel(surfaceEntity, ent->model) : nullptr;
    goldcraft::studio_stain::Contact contacts[goldcraft::studio_stain::MaxContacts];
    const auto contactCount = ProjectMonsterStains(surfaceEntity, ent->model,
        reinterpret_cast<const float (*)[3][4]>(state.bones.data()), h.numbones, contacts);
    bool drawContacts = false;
    struct SourceBinding
    {
        struct Unit
        {
            GLint texture{}, sampler{};
            GLuint bound{};
            bool saved{};
            void Bind(unsigned unit, GLuint id)
            {
                if (bound == id) return;
                glActiveTexture(GL_TEXTURE0 + unit);
                if (!saved)
                {
                    glGetIntegerv(GL_TEXTURE_BINDING_2D, &texture);
                    glGetIntegerv(GL_SAMPLER_BINDING, &sampler);
                    if (sampler) glBindSampler(unit, 0);
                    saved = true;
                }
                glBindTexture(GL_TEXTURE_2D, id);
                bound = id;
            }
            void Restore(unsigned unit)
            {
                if (!saved) return;
                glActiveTexture(GL_TEXTURE0 + unit);
                glBindTexture(GL_TEXTURE_2D, texture);
                if (sampler) glBindSampler(unit, sampler);
            }
        } maps[3];
        bool selfIllum{}, bump{};
        int mode{};
        void Apply(const Material& material, bool firstPerson)
        {
            const bool emit = (material.sourceFlags & 32) != 0;
            if (selfIllum != emit) glUniform1i(sourceSelfIllum, selfIllum = emit);
            const bool normal = material.normalMap != 0;
            if (normal != bump) glUniform1i(sourceBump, bump = normal);
            int next = 0;
            if (material.sourceFlags & 128)
            {
                next = 1 | (material.exponentMap ? 2 : 0) | (material.lightWarp ? 4 : 0) | (firstPerson ? 8 : 0);
                glUniform4fv(sourceLight, 6, material.sourceLight.data());
            }
            if (mode != next) glUniform1i(sourceMode, mode = next);
            if (normal) maps[0].Bind(4, material.normalMap);
            if (material.exponentMap) maps[1].Bind(5, material.exponentMap);
            if (material.lightWarp) maps[2].Bind(6, material.lightWarp);
            if (normal || material.exponentMap || material.lightWarp) glActiveTexture(GL_TEXTURE0);
        }
        ~SourceBinding()
        {
            if (selfIllum) glUniform1i(sourceSelfIllum, 0);
            if (bump) glUniform1i(sourceBump, 0);
            if (mode) glUniform1i(sourceMode, 0);
            for (unsigned i=0; i<3; ++i) maps[i].Restore(4+i);
            if (maps[0].saved || maps[1].saved || maps[2].saved) glActiveTexture(GL_TEXTURE0);
        }
    } sourceBinding;
    struct StainBinding
    {
        GLuint texture{};
        void Apply(const MetaRendererStudioStain& material)
        {
            if (material.texture != texture)
            {
                glActiveTexture(GL_TEXTURE0+MetaRendererStudioStainTextureUnit);
                glBindTexture(GL_TEXTURE_2D,material.texture);
                glActiveTexture(GL_TEXTURE0);
                texture=material.texture;
                if (!texture) glUniform4f(uniform.stainUv,0,0,0,0);
            }
            if (texture) glUniform4f(uniform.stainUv,material.scale[0],material.scale[1],
                material.offset[0],material.offset[1]);
        }
        ~StainBinding() { if (texture) Apply({}); }
    } stainBinding;
    struct EnchantBinding
    {
        bool bound{};
        void Apply(const MetaRendererStudioEnchant* effect)
        {
            if (bound == bool(effect)) return;
            bound = effect != nullptr;
            glActiveTexture(GL_TEXTURE0 + MetaRendererStudioEnchantTextureUnit);
            glBindTexture(GL_TEXTURE_2D, effect ? effect->texture : 0);
            glActiveTexture(GL_TEXTURE0);
            if (effect) glUniform4fv(enchantParams, 5, effect->params[0]);
            else glUniform4f(enchantParams, 0, 0, 0, 0);
        }
        ~EnchantBinding() { if (bound) Apply(nullptr); }
    } enchantBinding;
    if(!postFrame && !opaquePrepass)
    {
        alight_t lighting{};lighting.plightvec=state.lightDirection.data();studio.StudioDynamicLight(ent,&lighting);studio.StudioEntityLight(&lighting);
        std::copy_n(lighting.color,3,state.lightColor.begin());state.ambient=lighting.ambientlight;state.shade=lighting.shadelight;
    }
    bool uploaded = false;
    auto upload = [&]
    {
        if (submission) submission->Begin();
        else
        {
            Camera();
            if (world) ++worldStats.cameras;
        }
        if (viewModel && asset.sourceView) UploadView(*asset.sourceView, state);
        else glUniform4fv(uniform.bones,h.numbones*3,reinterpret_cast<const float*>(state.bones.data()));
        if (contactCount) glUniform4fv(contactStains, contactCount * 2, contacts[0].point);
        if (viewModel && asset.sourceView)
        {
            auto component = [&](const float* axis) {
                return axis[0]*state.lightDirection[0] + axis[1]*state.lightDirection[1] + axis[2]*state.lightDirection[2];
            };
            const float basis[]{view.forward[0],view.forward[1],view.forward[2],
                                -view.right[0],-view.right[1],-view.right[2],view.up[0],view.up[1],view.up[2]};
            glUniformMatrix3fv(sourceToWorld,1,GL_FALSE,basis);
            glUniform3f(uniform.eye,0,0,0);
            glUniform3f(uniform.light,component(view.forward),-component(view.right),component(view.up));
        }
        else glUniform3fv(uniform.light,1,state.lightDirection.data());
        glUniform3fv(uniform.lightColor,1,state.lightColor.data());
        glUniform1f(uniform.ambient,float(state.ambient));
        glUniform1f(uniform.shade,float(state.shade));
        if (!submission) { glBindVertexArray(asset.vao); glEnable(GL_DEPTH_TEST); }
        if (world)
        {
            ++worldStats.palettes;
            worldStats.paletteBytes += h.numbones * 12 * sizeof(float);
        }
        uploaded = true;
    };
    if (!submission) upload();
    const auto groups=asset.Data<mstudiobodyparts_t>(h.bodypartindex,h.numbodyparts);
    const auto skins=asset.Data<int16_t>(h.skinindex,h.numskinref*h.numskinfamilies);
    const int skin=std::clamp(int(ent->curstate.skin),0,h.numskinfamilies-1);
    // Alpha is shared across meshes in file order, with body overrides scoped
    // to one group, matching the verified engine material-loop trace.
    // Only registered world effects reach this pass without a weapon wrapper.
    // The engine updates renderamt throughout the activation ring's fade.
    const float opacity=world && !wrapper && ent->curstate.rendermode==kRenderTransTexture &&
        ent->curstate.renderamt<255 && BeamEffectIdentity(ent)
        ? std::clamp(ent->curstate.renderamt,0,255)/255.f : 1.f;
    float materialAlpha=opacity,savedAlpha=opacity;int lastGroup=-1;bool bodyAlpha=false;
    for(int pass=0;pass<2;++pass)
    {
    if(onlyPass>=0 && onlyPass!=pass)continue;
    lastGroup=-1;
    for(const auto& batch:asset.batches)
    {
        if(batch.group!=lastGroup)
        {
            if(bodyAlpha)materialAlpha=savedAlpha;
            savedAlpha=materialAlpha;lastGroup=batch.group;
            bodyAlpha=batch.group<state.body.Groups.size() && state.body.Groups[batch.group].Alpha>=0;
            if(bodyAlpha)materialAlpha=state.body.Groups[batch.group].Alpha/255.f;
        }
        const auto& group=groups[batch.group];int body=ent->curstate.body;
        if(batch.group<state.body.Groups.size() && state.body.Groups[batch.group].Body>=0)body=state.body.Groups[batch.group].Body;
        int selected=(std::max(0,body)/group.base)%group.nummodels;
        if(viewModel)selected=CharacterHandSubmodel(asset,batch.group,selected,ent->curstate.body);
        if(!asset.sourceView && batch.submodel!=selected)continue;
        const int index=asset.TextureIndex(batch,skins.subspan(skin*h.numskinref,h.numskinref));const auto& m=asset.materials[index];
        auto scroll=state.body.Scroll(batch.group);
        const bool transparent=(m.flags&0x20) || (m.special && m.blend!=Blend::Opaque) || m.fade>=0 || m.commonAlpha || m.commonAdd;
        if(transparent!=(pass==1) || (bodyAlpha && materialAlpha==0))continue;
        auto draw=EvaluateMaterial(m,m.flags,m.fade>=0?state.results[m.fade]:FadeResult{},materialAlpha);
        // HW 378E55A1 applies tint after gamma lighting. The shader's color
        // conversion preserves that order for both gamma and linear targets.
        if(LitWorldTintMaterial(m))for(size_t channel=0;channel<3;++channel)draw.color[channel]*=modelTint[channel];
        if(m.fade>=0 && state.results[m.fade].Active)state.fades[m.fade].Observe(state.results[m.fade].MarkCompleted);
        if(materialAlpha<=0)continue;
        GLuint texture=m.texture;float width=float(m.width),height=float(m.height);
        if (!m.sourceFrames.empty() && std::isfinite(state.time))
        {
            const double frame = std::max(0.,state.time)*m.sourceRate;
            texture = m.sourceFrames[size_t(std::fmod(frame,double(m.sourceFrames.size())))];
        }
        if (m.sourceFlags)
        {
            draw.fullbright = (m.sourceFlags & 1) != 0;
            for (size_t i = 0; i < 3; ++i) draw.color[i] *= m.sourceTint[i];
            if (m.sourceFlags & 8) draw.cull = false;
        }
        texture=SpriteTexture(asset,m,state,ent->curstate.sequence,texture);
        if(viewModel)ApplyHand(m,texture,width,height,scroll.data());
        if (!uploaded) upload();
        const auto* right = viewModel ? engine.pfnGetCvarPointer("cl_righthand") : nullptr;
        const bool culls = !asset.sourceView && draw.cull && !(right && right->value > 0);
        const bool writesDepth = draw.depth && (!postFrame || onlyPass == 0);
        if (submission)
            submission->MaterialState(asset.vao,texture,m,draw,writesDepth,culls,
                {1/width,1/height,scroll[0],scroll[1]});
        else
        {
            Blending(draw.blend);glDepthMask(writesDepth);GLState::Enable(GL_CULL_FACE,culls);glCullFace(GL_FRONT);
            glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,texture);glActiveTexture(GL_TEXTURE1);glBindTexture(GL_TEXTURE_CUBE_MAP,m.environment);glActiveTexture(GL_TEXTURE0);
            glUniform4f(uniform.uv,1/width,1/height,scroll[0],scroll[1]);glUniform4fv(uniform.color,1,draw.color.data());
            glUniform1i(uniform.fullbright,draw.fullbright);glUniform1i(uniform.masked,draw.masked);
            glUniform1i(uniform.flatshade,(m.flags&STUDIO_NF_FLATSHADE)!=0);
            glUniform1i(uniform.environment,m.environment!=0);glUniform1f(uniform.environmentAdd,m.environmentAdd);
            if (world) ++worldStats.materials;
        }
        if (stain)
        {
            MetaRendererStudioStain material{};
            if (!draw.fullbright && (draw.blend==Blend::Opaque || draw.blend==Blend::Masked) && m.sprite<0)
                BodyStainMaterial(stain,static_cast<unsigned>(index),m.stainArm,material);
            stainBinding.Apply(material);
        }
        if (contactCount)
        {
            const bool solid = !draw.fullbright && (draw.blend == Blend::Opaque || draw.blend == Blend::Masked) && m.sprite < 0;
            if (drawContacts != solid)
            {
                drawContacts = solid;
                glUniform1i(contactStainCount, solid ? contactCount : 0);
            }
        }
        if (enchant)
        {
            const bool solid = !m.enchantArm && !m.enchantEffect && m.sprite < 0 && !draw.fullbright &&
                draw.color[3] >= 1 && (draw.blend == Blend::Opaque || draw.blend == Blend::Masked);
            enchantBinding.Apply(solid ? enchant : nullptr);
            RecordEnchantMaterial(solid, m.enchantArm);
        }
        if (asset.sourceView || !asset.sourceMesh.empty()) sourceBinding.Apply(m,viewModel && asset.sourceView);
        if (world) ++worldStats.meshes;
        if (!state.severed)
        {
            glDrawElements(GL_TRIANGLES,batch.count,GL_UNSIGNED_INT,(void*)(size_t(batch.offset)*4));
            continue;
        }
        const auto& split = asset.cuts->batches[&batch - asset.batches.data()];
        auto render = [](CutRange range) {
            glDrawElements(GL_TRIANGLES, range.count, GL_UNSIGNED_INT,
                reinterpret_cast<const void*>(size_t(range.offset) * sizeof(unsigned)));
        };
        for (auto& faces : split.faces)
            if (!(faces.crossing & state.severed)) render(faces.range);
        bool opened = false;
        for (unsigned bits = state.severed; bits; bits &= bits - 1)
        {
            const auto cap = split.caps[std::countr_zero(bits)];
            if (!cap.count) continue;
            if (!opened)
            {
                glUniform1i(cutSurface, 1);
                glUniform4f(uniform.uv, 1, 1, 0, 0);
                glDisable(GL_CULL_FACE);
                opened = true;
            }
            render(cap);
            ++sever::stats.caps;
        }
        if (opened)
        {
            glUniform1i(cutSurface, 0);
            glUniform4f(uniform.uv, 1/width, 1/height, scroll[0], scroll[1]);
            GLState::Enable(GL_CULL_FACE, culls);
        }
    }
    if(bodyAlpha)materialAlpha=savedAlpha;bodyAlpha=false;
    }
    if (drawContacts) glUniform1i(contactStainCount, 0);
    if (!uploaded) ++worldStats.empty;
    ++draws;
}
void Quad(model_t* model,int index,const float* origin,float scale,float alpha,float angle,bool alphaBlend,bool overlay,bool flip)
{
    const auto* frame=SpriteFrameAt(model,index);if(!frame)return;
    float eye[3],up[3],right[3],normal[3];
    if(postFrame)for(int i=0;i<3;++i)
    {right[i]=postFrame->inverse_world_matrix[i];up[i]=postFrame->inverse_world_matrix[4+i];normal[i]=-postFrame->inverse_world_matrix[8+i];}
    else studio.GetViewInfo(eye,up,right,normal);
    const float sine=std::sin(angle),cosine=std::cos(angle);float u[3],r[3];
    for(int i=0;i<3;++i){u[i]=up[i]*cosine+right[i]*sine;r[i]=right[i]*cosine-up[i]*sine;}
    constexpr int corners[]{0,1,2,0,2,3};const float x[]{frame->left,frame->right,frame->right,frame->left};const float y[]{frame->up,frame->up,frame->down,frame->down};
    Vertex vertices[6]{};for(int i=0;i<6;++i){const int c=corners[i];for(int a=0;a<3;++a){vertices[i].position[a]=origin[a]+scale*(x[c]*r[a]+y[c]*u[a]);vertices[i].normal[a]=normal[a];}vertices[i].uv[0]=float((c==1 || c==2)!=flip);vertices[i].uv[1]=float(c>=2);}
    const float identity[]{1,0,0,0,0,1,0,0,0,0,1,0};glUniform4fv(uniform.bones,3,identity);
    glBindVertexArray(quadVAO);glBindBuffer(GL_ARRAY_BUFFER,quadVBO);glBufferSubData(GL_ARRAY_BUFFER,0,sizeof(vertices),vertices);
    glActiveTexture(GL_TEXTURE0);glBindTexture(GL_TEXTURE_2D,frame->texture);glUniform4f(uniform.uv,1,1,0,0);glUniform4f(uniform.color,1,1,1,alpha);
    glUniform1i(uniform.fullbright,1);glUniform1i(uniform.masked,0);glUniform1i(uniform.environment,0);Blending(alphaBlend?Blend::Alpha:Blend::AddAlpha);
    glDepthMask(GL_FALSE);glDisable(GL_CULL_FACE);GLState::Enable(GL_DEPTH_TEST,!overlay);glDrawArrays(GL_TRIANGLES,0,6);
}
void DrawEffects(const cl_entity_t* owner,double now,WorldSubmission* submission=nullptr)
{
    std::erase_if(effects,[&](const Effect& e){return now<e.birth || now-e.birth>=e.rule.Duration(e.sprite->numframes) || e.owner->model!=e.ownerModel || (e.rule.SequenceOnly && e.owner->curstate.sequence!=e.sequence) || (e.rule.Animate && !e.rule.Loop && e.first+(now-e.birth)*e.rule.FPS>=e.sprite->numframes);});
    for(auto& e:effects)
    {
        if(e.owner!=owner)continue;
        if(e.rule.Follow>=0){const auto it=states.find(e.owner);if(it==states.end() || e.rule.Follow>=it->second.attachments.size())continue;e.position=it->second.attachments[e.rule.Follow];}
        int frame=e.first;if(e.rule.Animate)frame+=int((now-e.birth)*e.rule.FPS);if(e.rule.Loop)frame%=e.sprite->numframes;
        const auto* hand=engine.pfnGetCvarPointer("cl_righthand");const bool viewmodel=owner==engine.GetViewModel();
        if (submission)
        {
            // Effects can be the only draw for an otherwise empty asset pass.
            submission->Begin();
            submission->Invalidate();
        }
        Quad(e.sprite,frame,e.position.data(),e.rule.Scale,1,e.angle,e.rule.Alpha,viewmodel && e.rule.Overlay,viewmodel && e.rule.HandFlip && hand && hand->value==0);
    }
}
void Revive(cl_entity_t* ent,State& state)
{
    if(!state.asset->revive || state.sequence<0 || state.sequence>=12 || state.sequence%6==1)return;
    const bool variant=state.sequence>=6,draw=state.sequence%6==2 && state.action<1.;const auto* hand=engine.pfnGetCvarPointer("cl_righthand");
    std::string name="sprites/ef_revivegun_";name+=draw?"draw":"idle";name+=variant?"2":"1";if(hand && hand->value==0)name+="_left";name+=".spr";
    auto* sprite=LoadEngineModel(name.c_str());if(!sprite || sprite->type!=mod_sprite || sprite->numframes<1)return;
    const auto phase=state.sequence%6==2?(draw?state.action:state.action-1):state.reviveTime;
    Quad(sprite,int(phase*(draw||variant?30:20))%sprite->numframes,state.attachments[5].data(),variant?.04f:.028f,250/255.f,0,false,true,false);
}
void DrawOwnedWorld(const MetaRendererPostSceneFrame& frame) noexcept
{
    if(!enabled || !enabled->value || !program)return;
    try
    {
        GLState save;postFrame=&frame;
        WorldSubmission pass;
        auto* submission = studioWorldBatch && studioWorldBatch->value == 1 ? &pass : nullptr;
        glDisable(GL_STENCIL_TEST);glDepthFunc(GL_LEQUAL);glDepthMask(GL_FALSE);
        // Host transparency/OIT has resolved and world depth is still intact.
        // No Renderer changes or viewmodel depth/projection are involved.
        auto distance=[](const WorldDraw& d){float value=0;for(int n=0;n<3;++n){const float x=d.entity->origin[n]-view.vieworg[n];value+=x*x;}return value;};
        std::array<WorldDraw,256> visible{};size_t count=0;
        for(auto& draw:worldDraws)
        {
            if(draw.entity && draw.frame==int(frame.frame_number) && WorldIdentity(draw.entity)==draw.identity &&
                draw.target==renderer->GetCurrentSceneFBO() &&
                std::equal(draw.world.begin(),draw.world.end(),frame.world_matrix) &&
                std::equal(draw.projection.begin(),draw.projection.end(),frame.projection_matrix))
                visible[count++]=draw;
            draw={};
        }
        std::sort(visible.begin(),visible.begin()+count,[&](const auto& a,const auto& b){return distance(a)>distance(b);});
        // World weapon bodies participate in occlusion before any transparent
        // weapon/effect layer. TEMPENTITY effects never write scene depth.
        for(size_t i=0;i<count;++i)if(WorldWeaponFor(visible[i].entity) && !visible[i].opaqueDrawn)
        {
            const auto found=states.find(visible[i].entity);
            if(found!=states.end())DrawAsset(visible[i].entity,*found->second.asset,found->second,0,submission);
        }
        for(size_t i=0;i<count;++i)
        {
            auto* entity=visible[i].entity;const auto found=states.find(entity);
            if(found==states.end())continue;
            auto& state=found->second;
            if(visible[i].events && state.eventFrame!=state.frame)
            {
                // StudioClientEvents reads the engine's current entity/header.
                // Dispatch only for this eligible main view, once per frame.
                auto* previous=studio.GetCurrentEntity();
                auto* previousHeader=currentStudioHeader;
                auto* previousModel=currentStudioModel;
                Bones previousBones{},previousLights{};
                memcpy(previousBones.data(),studio.StudioGetBoneTransform(),sizeof(Bones));
                memcpy(previousLights.data(),studio.StudioGetLightTransform(),sizeof(Bones));
                memcpy(studio.StudioGetBoneTransform(),state.bones.data(),sizeof(Bones));
                memcpy(studio.StudioGetLightTransform(),state.bones.data(),sizeof(Bones));
                renderer->SetCurrentEntity(entity);studio.StudioSetHeader(studio.Mod_Extradata(entity->model));studio.SetRenderModel(entity->model);
                pass.Invalidate();
                studio.StudioClientEvents();state.eventFrame=state.frame;
                renderer->SetCurrentEntity(previous);
                studio.StudioSetHeader(previousHeader);studio.SetRenderModel(previousModel);
                memcpy(studio.StudioGetBoneTransform(),previousBones.data(),sizeof(Bones));
                memcpy(studio.StudioGetLightTransform(),previousLights.data(),sizeof(Bones));
            }
            if(!visible[i].effectsOnly)
                DrawAsset(entity,*state.asset,state,WorldWeaponFor(entity) || visible[i].opaqueDrawn?1:-1,submission);
            DrawEffects(entity,state.time,submission);
        }
    }
    catch(const std::exception& e){engine.Con_Printf("CSOLSupport: world effects: %s\n",e.what());}
    postFrame=nullptr;
}
}

// HUD_DrawNormalTriangles: the host opaque phase, after the GBuffer resolve
// and before any translucent entity, TriAPI effect or particle. Drawing the
// opaque meshes of renderer-owned studio models (CSOL monsters, map effects,
// world weapons) here lets fire, smoke and fog in front of them cover them.
// Post-scene still draws their translucent meshes and effects afterwards.
void DrawOwnedOpaque()
{
    DrawGuestCofOpaqueScene();
    if(!enabled || !enabled->value || !program || !renderer || !postRenderer || !EnsureGL())return;
    auto* target=renderer->GetCurrentSceneFBO();
    // Main-view color targets only; shadow, water and portal passes keep
    // their existing behaviour (post-scene is likewise main-view only).
    if(!target || (target!=renderer->GetBackBufferFBO() && target!=renderer->GetBackBufferFBO3()))return;
    int frame;double now,old;studio.GetTimes(&frame,&now,&old);
    const float* world=renderer->GetWorldMatrix();const float* projection=renderer->GetProjectionMatrix();
    if(!world || !projection)return;
    try
    {
        GLState save;opaquePrepass=true;
        WorldSubmission pass;
        auto* submission = studioWorldBatch && studioWorldBatch->value == 1 ? &pass : nullptr;
        struct Reset{~Reset(){opaquePrepass=false;}} reset;
        glDisable(GL_STENCIL_TEST);glDepthFunc(GL_LEQUAL);
        for(auto& draw:worldDraws)
        {
            if(!draw.entity || draw.opaqueDrawn || draw.frame!=frame || WorldIdentity(draw.entity)!=draw.identity ||
                draw.target!=target || !std::equal(draw.world.begin(),draw.world.end(),world) ||
                !std::equal(draw.projection.begin(),draw.projection.end(),projection))continue;
            const auto found=states.find(draw.entity);
            if(found==states.end() || !found->second.asset)continue;
            DrawAsset(draw.entity,*found->second.asset,found->second,0,submission);
            draw.opaqueDrawn=true;++opaquePrepassDraws;
        }
    }
    catch(const std::exception& e){engine.Con_Printf("CSOLSupport: opaque world: %s\n",e.what());}
}

bool DrawWorldWeaponPoints(void (*drawStudio)())
{
    auto* source=studio.GetCurrentEntity();auto* model=currentStudioModel;
    if(!source || source==engine.GetViewModel() || !model || model->type!=mod_studio || !enabled || !enabled->value)return false;
    auto name=std::string_view(model->name,strnlen(model->name,sizeof(model->name)));
    // CS changes the studio header for a merged held weapon without updating
    // SetRenderModel (which still identifies the player). Match the active
    // header to that player's precached weapon before taking over its meshes.
    bool attached=name.starts_with("models/p_");
    if(!attached && source->curstate.weaponmodel>0)
    {
        auto* held=studio.GetModelByIndex(source->curstate.weaponmodel);
        if(held && held->type==mod_studio &&
            studio.Mod_Extradata(held)==currentStudioHeader)
        {model=held;name=std::string_view(model->name,strnlen(model->name,sizeof(model->name)));attached=true;}
    }
    const bool character=source->player && name.starts_with("models/player/csol");
    // CSOL map effects and monsters carry the same external material policy
    // as weapons (for example ef_hole's $0a textures). Let the asset decide
    // whether it needs this renderer instead of restricting it to p_/w_.
    // A merged player header still belongs to the native player renderer.
    if(source->player && !attached && !character)return false;
    if(!attached && source->model!=model)return false;
    if((attached || character) && HostDrawsLocalHeldWeapon(source))return false;
    if(!EnsureGL() || !renderer || !postRenderer || failures.contains(model))return false;
    try
    {
        auto [cached,asset]=CachedAsset(model);
        if(!cached){GLState save;asset=GetAsset(model);}
        if(!asset)return false;
        const bool nativePlayer=character && asset->nativePlayer;
        if(nativePlayer && !asset->spriteEvents && asset->sprites.empty())
            return DrawPlayerSkins(*asset,source->curstate.sequence,nullptr,drawStudio);
        const auto hits = asset->cuts && !attached ? MonsterHits(source, model) : MonsterContacts{};
        if(!nativePlayer && !asset->special && hits.hits.empty())
        {
            const auto& color=source->curstate.rendercolor;
            const bool colored=(color.r|color.g|color.b) && (color.r!=255 || color.g!=255 || color.b!=255);
            if(!colored || !NetworkWorldTint(source,attached) ||
                asset->materials.empty() ||
                !std::all_of(asset->materials.begin(),asset->materials.end(),LitWorldTintMaterial))return false;
        }
        if((!nativePlayer && !asset->vao) || (!program && (!nativePlayer || asset->spriteEvents))){
            GLState save;if(!nativePlayer)EnsureGeometry(*asset);Program();
        }
        int frame;double now,old;studio.GetTimes(&frame,&now,&old);
        auto slot=std::find_if(worldWeapons.begin(),worldWeapons.end(),[&](const WorldWeapon& w){return w.source==source && w.weaponModel==model;});
        if(slot==worldWeapons.end())slot=std::find_if(worldWeapons.begin(),worldWeapons.end(),[&](const WorldWeapon& w){return !w.source || w.frame+2<frame;});
        if(slot==worldWeapons.end())return false;
        if(slot->source!=source || slot->weaponModel!=model || slot->sourceModel!=source->model || slot->frame+2<frame)
        {
            ForgetSceneEntity(&slot->entity);*slot={};
            if(++worldWeaponGeneration==0)++worldWeaponGeneration;
            slot->generation=worldWeaponGeneration;
        }
        slot->source=source;slot->sourceModel=source->model;slot->weaponModel=model;slot->attached=attached;slot->frame=frame;
        slot->entity=*source;slot->entity.model=model;
        // The host has already merged the held model's bones into the player.
        // Its sequence number is not the player's skull8 sequence.
        if(attached){slot->entity.curstate.sequence=0;slot->entity.curstate.frame=0;}
        auto& state=Capture(&slot->entity,*asset);
        state.severed = sever::Update(source, *asset, state.bones, hits, now);
        if(nativePlayer && !asset->spriteEvents)
            return DrawPlayerSkins(*asset,source->curstate.sequence,&state,drawStudio);
        if(!nativePlayer){
            alight_t lighting{};lighting.plightvec=state.lightDirection.data();studio.StudioDynamicLight(source,&lighting);studio.StudioEntityLight(&lighting);
            std::copy_n(lighting.color,3,state.lightColor.begin());state.ambient=lighting.ambientlight;state.shade=lighting.shadelight;
        }
        auto draw=std::find_if(worldDraws.begin(),worldDraws.end(),[&](const WorldDraw& d){return d.entity==&slot->entity || !d.entity;});
        if(draw==worldDraws.end())return false;
        *draw={&slot->entity,slot->generation,frame,false,renderer->GetCurrentSceneFBO(),nativePlayer,nativePlayer};
        std::copy_n(renderer->GetWorldMatrix(),16,draw->world.begin());std::copy_n(renderer->GetProjectionMatrix(),16,draw->projection.begin());
        return !nativePlayer || DrawPlayerSkins(*asset,source->curstate.sequence,&state,drawStudio);
    }
    catch(const std::exception& error){failures.insert(model);engine.Con_Printf("CSOLSupport: world weapon %s: %s\n",model->name,error.what());return false;}
}

bool GuestCofHasViewFlashRenderer() noexcept { return renderer != nullptr; }

void DrawGuestCofViewEntity(cl_entity_t& flash, cl_entity_t& viewModel) noexcept
{
    if (!renderer) return;
    auto* previousHeader = currentStudioHeader;
    auto* previousModel = currentStudioModel;
    renderer->SetCurrentEntity(&flash);
    renderer->DrawCurrentEntity(true);
    renderer->SetCurrentEntity(&viewModel);
    studio.StudioSetHeader(previousHeader);
    studio.SetRenderModel(previousModel);
}

bool DrawModel(cl_entity_t* ent,int flags,int (*original)(int))
{
    if(!ent->model || !enabled || !enabled->value)return false;
    const bool isView=ent==engine.GetViewModel();
    const unsigned worldIdentity=isView?0:BeamEffectIdentity(ent);
    if(!isView && !worldIdentity)return false;
    if(!EnsureGL())return false;
    BodyStainViewScope stainView(isView?ent:nullptr);
    AmmoEnchantViewScope enchantView(isView?ent:nullptr);
    StockHandScope stockHands(isView?ent:nullptr);
    if(!isView)
    {
        if(!worldIdentity || !postRenderer)return false;
        try
        {
            auto [cached,asset]=CachedAsset(ent->model);
            if(!cached || !asset || !asset->vao || !program)
            {GLState save;if(!cached)asset=GetAsset(ent->model);if(!asset)return false;EnsureGeometry(*asset);Program();}
            // Ask the host for unscaled bones, then apply scale exactly once in
            // Capture. Client implementations differ in whether they scale here.
            const float scale=ent->curstate.scale;ent->curstate.scale=1;
            const int result=original(flags&~(STUDIO_RENDER|STUDIO_EVENTS));ent->curstate.scale=scale;
            if(!result)return true;
            auto& state=Capture(ent,*asset);
            if(flags&STUDIO_EVENTS)state.eventRequestedFrame=state.frame;
            alight_t lighting{};lighting.plightvec=state.lightDirection.data();studio.StudioDynamicLight(ent,&lighting);studio.StudioEntityLight(&lighting);
            std::copy_n(lighting.color,3,state.lightColor.begin());state.ambient=lighting.ambientlight;state.shade=lighting.shadelight;
            if(flags&STUDIO_RENDER)
            {
                auto slot=std::find_if(worldDraws.begin(),worldDraws.end(),[&](const WorldDraw& d){return d.entity==ent || !d.entity;});
                if(slot!=worldDraws.end())
                {
                    *slot={ent,worldIdentity,state.frame,state.eventRequestedFrame==state.frame,renderer->GetCurrentSceneFBO()};
                    std::copy_n(renderer->GetWorldMatrix(),16,slot->world.begin());
                    std::copy_n(renderer->GetProjectionMatrix(),16,slot->projection.begin());
                }
            }
        }
        catch(const std::exception& error){engine.Con_Printf("CSOLSupport: world model: %s\n",error.what());}
        return true;
    }
    if(presentationModel!=ent->model){presentationModel=ent->model;viewState.reset();parts={};}
    const char* name=ent->model->name;if(failures.contains(ent->model))return false;
    auto [cached,asset]=CachedAsset(ent->model);
    try {
        if(!cached || !program || (asset && !asset->handAdaptationChecked && ViewCharacter())) {
            GLState save;if(!cached)asset=GetAsset(ent->model);asset=ViewHandAsset(asset);if(asset && asset->special)Program();
        } else if(asset && ViewCharacter() && asset->adaptedHands)asset=asset->adaptedHands.get();
    }
    catch(const std::exception& error){failures.insert(ent->model);engine.Con_Printf("CSOLSupport: %s: %s\n",name,error.what());return false;}
    if(!asset || !asset->special)return false;
    const double now=engine.GetClientTime();
    if(pendingView.Value)
    {
        const auto index=pendingView.Value->Model;
        if(studio.GetModelByIndex(int(index))==ent->model)
        {
            if(auto message=pendingView.Take(index,now))
            {if(message->Skin<asset->Header().numskinfamilies)viewState=*message;else ++rejectedMessages;}
        }
        else pendingView.Take(0,now);
    }
    // Temporary draw overrides do not rewrite the native client's prediction.
    const auto skin=ent->curstate.skin;const auto body=ent->curstate.body;
    struct RestorePresentation{cl_entity_t* ent;short skin;int body;~RestorePresentation(){ent->curstate.skin=skin;ent->curstate.body=body;}} restore{ent,skin,body};
    if(viewState){ent->curstate.skin=viewState->Skin;ent->curstate.body=viewState->Body;}
    if (const int soulSkin = SoulViewSkin(ent); soulSkin >= 0 && soulSkin < asset->Header().numskinfamilies)
    {
        const auto* character = ViewCharacter();
        ent->curstate.skin = short(soulSkin);
        ent->curstate.body = ((!character || character->male) ? 2 : 0) + int(soulSkin == 1);
    }
    const int beamSkin=BeamgunViewSkin(ent);
    if(beamSkin>=0 && beamSkin<asset->Header().numskinfamilies)ent->curstate.skin=short(beamSkin);
    stockHands.PrepareCustomRender(flags);
    MeleeHandScope meleeHands(ent, flags);
    if(!original(flags & ~(STUDIO_RENDER|STUDIO_EVENTS)))return true;
    try
    {
        auto& state=Capture(ent,*asset);
        if(flags&STUDIO_EVENTS)stockHands.ClientEvents();
        if(flags&STUDIO_RENDER){GLState save;UpdateHands();DrawAsset(ent,*asset,state);DrawParts(ent,*asset,state,original);Camera();DrawEffects(ent,state.time);Revive(ent,state);}
    }
    catch(const std::exception& error){failures.insert(ent->model);engine.Con_Printf("CSOLSupport: %s: %s\n",name,error.what());}
    return true;
}
void ObserveStudioEventSequence(const cl_entity_t* entity,model_t* model,int flags)
{
    if(!(flags&STUDIO_EVENTS) || !entity || !model || model->type!=mod_studio || !studio.Mod_Extradata)return;
    const auto* header=static_cast<const studiohdr_t*>(studio.Mod_Extradata(model));
    const auto* sequence=StudioSequence(header,entity->curstate.sequence);
    if(!sequence)return;
    studioEventGuard.Observe(entity,model,entity->curstate.sequence,(sequence->flags&STUDIO_LOOPING)!=0,
        entity->curstate.frame,entity->curstate.animtime,entity->curstate.framerate,entity->curstate.messagenum,
        engine.GetViewModel && entity==engine.GetViewModel());
}
void StudioEvent(const mstudioevent_t* event,const cl_entity_t* entity)
{
    if(event && entity && currentStudioModel && currentStudioModel->type==mod_studio &&
        studio.GetCurrentEntity && studio.Mod_Extradata)
    {
        bool looping{};
        if(StudioEventLooping(event,entity,studio.GetCurrentEntity(),currentStudioModel,
            static_cast<const studiohdr_t*>(currentStudioHeader),studio.Mod_Extradata(currentStudioModel),looping))
        {
            ObserveStudioEventSequence(entity,currentStudioModel,STUDIO_EVENTS);
            if(studioEventGuard.Repeated(entity,currentStudioModel,entity->curstate.sequence,looping,
                entity->latched.sequencetime,entity->curstate.animtime,event))return;
        }
    }
    if(event && entity && entity->model && SkipStudioSound(
        {entity->model->name,strnlen(entity->model->name,sizeof(entity->model->name))},event->event,
        {event->options,strnlen(event->options,sizeof(event->options))}))return;
    if(CofLightEquipmentEvent(event,entity))return;
    if(GuestCofMuzzleStudioEvent(event,entity))return;
    if(GuestCofStudioEvent(event,entity))return;
    if(NumericMuzzleStudioEvent(event,entity))return;
    if(MachinegunStudioEvent(event,entity))return;
    if(EmotionVoiceStudioEvent(event,entity))return;
    const auto soundDiagnostic=ObserveStudioSound(event,entity);
    if(event && entity && event->options[0]!='#' && (event->event==5005 || event->event==5008))
    {
        const std::string_view options(event->options,strnlen(event->options,sizeof(event->options)));
        if(event->event==5005)
        {
            if(options.size()>3 && options.size()<sizeof(event->options) && engine.pfnPlaySoundByNameAtLocation)
            {
                // Original HUD_StudioEvent 02A41894 uses signed bytes, not
                // ASCII digits; the engine sound entry clamps the result.
                #pragma clang fp contract(off)
                const float volume=(float(static_cast<signed char>(options[1]))*.1f+
                    float(static_cast<signed char>(options[0])))+float(static_cast<signed char>(options[2]))*.01f;
                float position[3];std::copy_n(entity->attachment[0],3,position);
                StudioSoundPhase(soundDiagnostic,1);
                engine.pfnPlaySoundByNameAtLocation(event->options+3,volume,position);
                StudioSoundPhase(soundDiagnostic,2);
            }
            return;
        }
        // The original adds 10000 for viewmodel options before this switch,
        // so the five world-footstep variants cannot match a viewmodel.
        if(engine.GetViewModel && entity==engine.GetViewModel())return;
        if(options.size()==sizeof(event->options))return;
        const char* sound{};
        switch(std::atoi(event->options))
        {
        case 0:case 3:sound=(std::rand()&1)?"zombi/boss_footstep_1.wav":"zombi/boss_footstep_2.wav";break;
        case 1:sound="zombi/oberon/knife_walk1.wav";break;
        case 2:sound="zombi/oberon/knife_walk2.wav";break;
        case 4:sound="zombi/boss_footstep_1.wav";break;
        }
        if(sound && engine.pfnPlaySoundByNameAtLocation)
        {
            float position[3];std::copy_n(entity->origin,3,position);
            StudioSoundPhase(soundDiagnostic,1);
            engine.pfnPlaySoundByNameAtLocation(sound,1,position);
            StudioSoundPhase(soundDiagnostic,2);
        }
        return;
    }
    if(!event || event->options[0]!='#')
    {
        if(downstream.HUD_StudioEvent)
        {StudioSoundPhase(soundDiagnostic,4);downstream.HUD_StudioEvent(event,entity);StudioSoundPhase(soundDiagnostic,8);}
        return;
    }
    try
    {
        if(event->event<5000 || event->event>5639)
        {if(downstream.HUD_StudioEvent)downstream.HUD_StudioEvent(event,entity);return;}
        const auto parsed=ParseSpriteEvent(event->event,{event->options,strnlen(event->options,64)});
        auto it=states.find(entity);
        const cl_entity_t* owner=entity;
        if(it==states.end())
        {
            // Studio events refer to the host entity; queued world meshes
            // retain a presentation copy with the same model and pose.
            const auto draw=std::find_if(worldWeapons.begin(),worldWeapons.end(),[&](const WorldWeapon& world)
            {return entity && world.source==entity && world.weaponModel==entity->model && WorldIdentity(&world.entity)==world.generation;});
            if(draw!=worldWeapons.end()){owner=&draw->entity;it=states.find(owner);}
        }
        if(!parsed || it==states.end())
        {if(downstream.HUD_StudioEvent)downstream.HUD_StudioEvent(event,entity);return;}
        if(effects.size()>=256)return;
        const auto& rule=*parsed;const auto& state=it->second;if(rule.Attachment>=state.attachments.size() || rule.Follow>=int(state.attachments.size()))return;
        auto* sprite=LoadEngineModel(StudioFlashResource(state.asset->name, rule.Resource).c_str());if(!sprite || sprite->type!=mod_sprite || sprite->numframes<1)return;
        Effect e;e.owner=owner;e.ownerModel=owner->model;e.sprite=sprite;e.rule=rule;e.sequence=owner->curstate.sequence;e.birth=state.time;e.position=state.attachments[rule.Attachment];
        if(rule.RandomFrame)e.first=engine.pfnRandomLong(0,sprite->numframes-1);
        if(rule.Rotation==1 || rule.Rotation==2)e.angle=engine.pfnRandomLong(0,rule.Rotation==1?20:359)*3.14159265f/180;
        effects.push_back(std::move(e));++eventCount;
    }
    catch(const std::exception& error){engine.Con_Printf("CSOLSupport: event: %s\n",error.what());}
}
static void DrawBloodFlow()
{
    if (!sever::enabled || sever::enabled->value <= 0)
    {
        sever::flow::Clear();
        return;
    }
    if (!program || !renderer || !renderer->GetWorldMatrix() || !renderer->GetProjectionMatrix()) return;
    int frame;
    double now, old;
    studio.GetTimes(&frame, &now, &old);
    sever::flow::Build(now, renderer->GetWorldMatrix());
    const auto& batch = sever::flow::batch;
    if (!batch.size) return;

    Camera();
    const float identity[]{1,0,0,0, 0,1,0,0, 0,0,1,0};
    glUniform4fv(uniform.bones, 3, identity);
    glUniform4f(uniform.uv, 1, 1, 0, 0);
    glUniform1i(cutSurface, 2);
    glBindVertexArray(quadVAO);
    glBindBuffer(GL_ARRAY_BUFFER, quadVBO);
    // Quad() reuses the first six vertices for sprite draws.
    glBufferData(GL_ARRAY_BUFFER, std::max(6u, batch.size)*sizeof(Vertex), batch.vertices.data(), GL_STREAM_DRAW);
    Blending(Blend::Alpha);
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glDisable(GL_CULL_FACE);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, batch.size);
    glUniform1i(cutSurface, 0);
}
void DrawWorldEffects()
{
    if (!enabled || !enabled->value || !EnsureGL()) return;
    GLState save;
    DrawBeamgunTracers();
    DrawCannonSmoke();
    DrawScenarioSmoke();
    DrawEliteVisuals();
    DrawFrozenSmoke();
    DrawBalrog11Flame();
    DrawParticleEffects();
    DrawBloodFlow();
}
bool EnsureGraphics(){return EnsureGL();}
void InitializeScene()
{
    enabled=engine.pfnRegisterVariable("csol_enable","1",FCVAR_ARCHIVE);InitializeHands();
    InitializeStudioPoses();
    sever::Initialize();
    studioWorldBatch=engine.pfnRegisterVariable("csol_studio_world_batch","1",0);
    studioSoundDiagnostics=engine.pfnRegisterVariable("csol_studio_sound_diagnostics","0",0);
    // HookUserMsg only replaces an existing message; CsolPart is a new message.
    engine.pfnHookUserMsg("CsolPart",PartMessage);
    engine.pfnHookUserMsg("CsolView",ViewMessage);
    wchar_t path[32768]{};const auto size=GetEnvironmentVariableW(L"CSOL_DIAGNOSTIC_PATH",path,DWORD(std::size(path)));
    if(size>0 && size<std::size(path))
    {
        goldcraft::diagnostics::Config config;
        config.status_path=path;
        config.log_enabled=false;
        if(!diagnosticIo.start(std::move(config)))
            engine.Con_Printf("CSOLSupport: could not start scene diagnostics\n");
    }
}
void ShutdownSceneDiagnostics() noexcept
{
    diagnosticIo.stop();
    nextDiagnostic=0;
}
void ClearScene()
{
    sever::Reset();
    ResetStudioPoses();
    ResetCofLightEquipment();
    InvalidateGuestCofAdmission();
    ClearGuestCofScene();
    studioEventGuard.Clear();
    ResetEmotionVoices();
    ResetBalrog11Flame();
    ResetParticleEffects();
    studioSounds={};studioSoundSerial=studioSoundDuplicates=0;studioSoundCounts={};
    if(postRenderer)postRenderer->UnregisterPostSceneCallbacks(&worldCallbacks);
    postRenderer=nullptr;postFrame=nullptr;worldDraws={};
    states.clear();effects.clear();failures.clear();parts={};
    ResetStockHands();
    for(auto& weapon:worldWeapons)weapon={};
    pendingParts={};pendingView={};viewState.reset();presentationModel=nullptr;nextDiagnostic=0;
    const bool deleteGraphics=glewReady && graphicsContext && graphicsContext==wglGetCurrentContext();
    if(deleteGraphics)ResetBeamScope();
    ClearAssets(deleteGraphics);
    if(deleteGraphics){if(program)glDeleteProgram(program);if(quadVAO)glDeleteVertexArrays(1,&quadVAO);if(quadVBO)glDeleteBuffers(1,&quadVBO);}
    program=quadVAO=quadVBO=0;glewReady=false;graphicsContext=nullptr;renderer=nullptr;draws=eventCount=0;partMessages=viewMessages=rejectedMessages=0;
    ResetBeamScope();
}
void ForgetSceneEntity(const cl_entity_t* entity)
{
    states.erase(entity);
    std::erase_if(effects,[&](const Effect& e){return e.owner==entity;});
    for(auto& draw:worldDraws)if(draw.entity==entity)draw={};
}
void SceneFrame()
{
    StudioPoseFrame();
    GuestCofSceneFrame();
    PruneBeamEffects();
    int frame;double time,old;studio.GetTimes(&frame,&time,&old);
    for(auto& weapon:worldWeapons)if(weapon.source && (weapon.frame+2<frame || frame<weapon.frame))
    {ForgetSceneEntity(&weapon.entity);weapon={};}
    // Explicitly enabled local test diagnostics; no per-frame file I/O in normal play.
    if(!diagnosticIo.status_enabled())return;
    const double now=engine.GetClientTime();if(now<nextDiagnostic)return;nextDiagnostic=now+.1;
    const auto* ent=engine.GetViewModel();const auto found=states.find(ent);const State* state=found==states.end()?nullptr:&found->second;
    std::ostringstream file;
    file<<"{\"time\":"<<now<<",\"draws\":"<<draws<<",\"opaquePrepass\":"<<opaquePrepassDraws<<",\"events\":"<<eventCount<<",\"effects\":"<<effects.size()
        <<",\"failures\":"<<failures.size()<<",\"partMessages\":"<<partMessages<<",\"viewMessages\":"<<viewMessages<<",\"rejectedMessages\":"<<rejectedMessages
        <<",\"skin\":"<<(viewState?int(viewState->Skin):ent?int(ent->curstate.skin):-1)<<",\"sequence\":"<<(state?state->sequence:-1)<<",\"parts\":[";
    for(size_t i=0;i<parts.slots.size();++i){if(i)file<<',';file<<(parts.slots[i].model?parts.slots[i].sequence:-1);}
    file<<"],\"bodyGroups\":[";
    if(state)for(size_t i=0;i<state->body.Groups.size();++i){if(i)file<<',';const auto& group=state->body.Groups[i];file<<'['<<group.Body<<','<<group.Alpha<<']';}
    file<<']';WeaponDiagnostics(file);GuestCofAdmissionDiagnostics(file);CameraDiagnostics(file);ProjectileDiagnostics(file);CharacterDiagnostics(file);PlayerAnimationDiagnostics(file);StockHandDiagnostics(file);BuyMenuDiagnostics(file);Balrog11FlameDiagnostics(file);RenderSettingsDiagnostics(file);StudioSoundDiagnostics(file);
    StudioPoseDiagnostics(file);
    const auto& cuts = sever::stats;
    file<<",\"dismemberment\":{\"bullet\":"<<(sever::physics != nullptr)
        <<",\"active\":"<<(sever::enabled && sever::enabled->value > 0)
        <<",\"bone\":"<<cuts.lastBone<<",\"part\":"<<cuts.lastPart
        <<",\"solid\":"<<cuts.solid<<",\"activity\":"<<cuts.activity
        <<",\"hits\":"<<cuts.hits<<",\"cuts\":"<<cuts.cuts<<",\"released\":"<<cuts.released
        <<",\"live\":"<<cuts.live<<",\"jets\":"<<cuts.jets<<",\"caps\":"<<cuts.caps
        <<",\"flowSamples\":"<<sever::flow::counts.samples<<",\"flowFrames\":"<<sever::flow::counts.frames
        <<",\"flowTraces\":"<<sever::flow::counts.traces<<",\"splashFrames\":"<<sever::flow::counts.splashes
        <<",\"peakFlowVertices\":"<<sever::flow::counts.peakVertices
        <<",\"groups\":["<<cuts.groups[0]<<','<<cuts.groups[1]<<','<<cuts.groups[2]<<','
        <<cuts.groups[3]<<','<<cuts.groups[4]<<"]}";
    file<<",\"studioWorld\":{\"batched\":"<<(studioWorldBatch && studioWorldBatch->value == 1)
        <<",\"assets\":"<<worldStats.assets<<",\"meshes\":"<<worldStats.meshes
        <<",\"cameras\":"<<worldStats.cameras<<",\"palettes\":"<<worldStats.palettes
        <<",\"paletteBytes\":"<<worldStats.paletteBytes<<",\"diffuseBinds\":"<<worldStats.materials
        <<",\"empty\":"<<worldStats.empty<<'}';
    SirenWaveDiagnostics(file);
    const auto* hands=ViewCharacter() && state && state->asset?state->asset:nullptr;
    const int handBody=ent?ent->curstate.body:0;
    file<<",\"handAdapter\":{\"meshes\":"<<(hands?hands->adaptedMeshes:0)<<",\"bones\":"<<(hands?hands->adaptedBones:0)
        <<",\"body\":"<<handBody<<",\"conditionalGroups\":"<<(hands?hands->handBodygroups.size():0)
        <<",\"submodel\":"<<(hands && !hands->handBodygroups.empty()?CharacterHandSubmodel(*hands,hands->Header().numbodyparts-1,0,handBody):-1)<<'}';file<<'}';
    diagnosticIo.snapshot(file.view());
}
void Report()
{
    engine.Con_Printf("CSOLSupport independent DLL: assets=%u draws=%d events=%d active=%u rendererAPI=%d partMessages=%d viewMessages=%d rejected=%d\n",unsigned(AssetCount()),draws,eventCount,unsigned(effects.size()),renderer!=nullptr,partMessages,viewMessages,rejectedMessages);
    if(studioSoundDiagnostics && studioSoundDiagnostics->value>0)
    {
        std::ostringstream report;report<<"{\"diagnostic\":\"model-sound\"";StudioSoundDiagnostics(report);report<<'}';
        const auto text=report.str();
        // Con_Printf's bounded format buffer must not truncate the event ring.
        for(std::size_t offset=0;offset<text.size();offset+=512)
            engine.Con_Printf("%s",text.substr(offset,512).c_str());
        engine.Con_Printf("\n");
    }
}
}
