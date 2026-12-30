// SPDX-License-Identifier: GPL-3.0-or-later
#include "mastery_prediction.hpp"
#include "beamgun.hpp"
#include "weapon_module.hpp"
#include "weapon_inventory.hpp"
#include "../scenario/core/human_kick.hpp"
#include "../character_skill_effects.hpp"
#include "../camera.hpp"
#include "../../weapons/beamgun_prediction.hpp"
#include "../../weapons/beamgun_effects.hpp"
#include "../../weapons/beamgun_beam.hpp"
#include <r_efx.h>
#include <event_api.h>
#include <triangleapi.h>
#include <in_buttons.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <cstdio>
#include <ostream>
#include <limits>
#include <climits>

namespace csol::client
{
namespace
{
WeaponCurrent current;
BeamWeaponState predicted;
bool havePrediction{};
int presentedWeapon{}, presentedModel{};
int predictionCalls{}, draws{}, effectMessages{}, rejectedEffects{};
int predictedReserve{};
struct Sprite { int handle{}; wrect_t rect{}; };
Sprite digits[10], ammo, energy;
SCREENINFO screen{};
std::array<int, 33> jumping{};
int effectGeneration = 1;
std::array<bool,33> tracerSide{};
struct Tracer
{
    model_t* sprite{};
    std::array<float,3> start{}, velocity{};
    double birth{}, life{};
};
std::array<Tracer,256> tracers;
struct ChargedBeam
{
    model_t* sprite{};
    BeamPoint start{},end{};
    float birth{},die{},width{},brightness{};
    int fps{};
    float frequency{};
    double lastFrame{-1};
};
constexpr std::size_t WeaponBeams = 64;
constexpr std::size_t LaserBeams = 96; // 60 shots/s x 3 rays x 0.5 s, plus one frame of slack.
std::array<ChargedBeam,WeaponBeams + 2 * LaserBeams> chargedBeams;
std::array<std::size_t,2> nextLaser{};
struct OwnedEffect { TEMPENTITY* temp{};model_t* model{};int generation{};float birth{};bool follow{}; };
std::array<OwnedEffect,256> ownedEffects;
int ownedGeneration{};

void UpdateEffect(TEMPENTITY* entity, float, float now);
// Messages use packet time. The immediately following interpolated frame
// can precede creation even though the same live tempent still owns the slot.
bool Owns(const OwnedEffect& effect, double now)
{
    const auto* temp=effect.temp;
    if(!temp || temp->callback!=UpdateEffect || temp->entity.model!=effect.model ||
        temp->entity.curstate.iuser2!=effect.generation || temp->entity.curstate.animtime!=effect.birth ||
        (temp->flags&FTENT_NOMODEL))return false;
    if(now<temp->die)return true;
    // 02A42253..02A422B4. For a fading tempent die starts the fade.
    // Keep routing it through its own materials until the last visible frame.
    if(!(temp->flags&FTENT_FADEOUT) || !(temp->fadeSpeed>0))return false;
    return temp->entity.baseline.renderamt*(1.f+float(temp->die-now)*temp->fadeSpeed)>=1.f;
}
void ForgetEffects()
{
    for(auto& effect:ownedEffects)if(effect.temp){ForgetSceneEntity(&effect.temp->entity);effect={};}
}

void Follow(TEMPENTITY* entity, float, float now)
{
    const int owner = entity->clientIndex;
    auto* player = owner > 0 && owner <= 32 ? engine.GetEntityByIndex(owner) : nullptr;
    if (!player || !player->model || (player->curstate.effects & EF_NODRAW) ||
        (entity->entity.curstate.iuser1 && (jumping[owner] != entity->entity.curstate.iuser1 ||
            !player->curstate.weaponmodel || (player->curstate.solid == 0 && owner != view.viewentity))))
    { entity->die = now; entity->flags |= FTENT_NOMODEL; return; }
    std::copy_n(player->origin, 3, entity->entity.origin);
    std::copy_n(player->angles, 3, entity->entity.angles);
}
void UpdateEffect(TEMPENTITY* entity, float dt, float now)
{
    for(auto& effect:ownedEffects)if(effect.temp==entity)
    {
        if(!Owns(effect,now)){ForgetSceneEntity(&entity->entity);effect={};return;}
        if(effect.follow)Follow(entity,dt,now);
        return;
    }
    entity->die=now;
    entity->flags=(entity->flags&~FTENT_FADEOUT)|FTENT_NOMODEL;
}
void RegisterEffect(TEMPENTITY* entity, bool follow)
{
    entity->flags |= FTENT_CLIENTCUSTOM;
    entity->callback = UpdateEffect;
    const double now=entity->entity.curstate.animtime;
    for(auto& effect:ownedEffects)if(effect.temp==entity || !Owns(effect,now))
    {if(effect.temp)ForgetSceneEntity(&effect.temp->entity);effect={};}
    auto slot=std::find_if(ownedEffects.begin(),ownedEffects.end(),[](const OwnedEffect& e){return !e.temp;});
    if(slot==ownedEffects.end()){
        entity->die=float(now);
        entity->flags=(entity->flags&~FTENT_FADEOUT)|FTENT_NOMODEL;
        return;
    }
    ownedGeneration=ownedGeneration==INT_MAX?1:ownedGeneration+1;
    entity->entity.curstate.iuser2=ownedGeneration;
    *slot={entity,entity->entity.model,ownedGeneration,entity->entity.curstate.animtime,follow};
}
int ModelIndex(const char* name)
{
    int index = 0;
    return engine.CL_LoadModel && engine.CL_LoadModel(name, &index) ? index : 0;
}
void EffectModel(const BeamEffect& effect, const char* suffix, float life, bool follow, bool atImpact=false, float scale=1)
{
    char name[128]; std::snprintf(name, sizeof(name), "models/ef_%s_%s.mdl", effect.weapon == BeamgunLEId ? "beamgunle" : "beamgun", suffix);
    const int index = ModelIndex(name);
    if (!index || !engine.pEfxAPI || !engine.pEfxAPI->R_TempModel) return;
    float zero[3]{}, angles[3]{};
    auto origin = atImpact ? effect.end : effect.origin;
    if (!atImpact) if (auto* player = engine.GetEntityByIndex(effect.owner)) std::copy_n(player->angles, 3, angles);
    auto* entity = engine.pEfxAPI->R_TempModel(origin.data(), zero, angles, life, index, 0);
    if (!entity) return;
    entity->flags = FTENT_PERSIST | FTENT_CLIENTCUSTOM;
    entity->entity.curstate.framerate = 1;
    entity->entity.curstate.renderamt = 255;
    entity->entity.curstate.scale = scale;
    entity->entity.curstate.animtime = engine.GetClientTime();
    entity->entity.curstate.rendermode = kRenderTransTexture;
    RegisterEffect(entity,follow);
    if (follow)
    {
        entity->clientIndex = effect.owner;
        entity->flags |= FTENT_CLIENTCUSTOM;
        entity->entity.curstate.iuser1 = effect.mode == 4 && effect.phase == 1 ? jumping[effect.owner] : 0;
    }
}
void Impact(const BeamEffect& effect, const char* suffix, float scale, float life=.83f, int renderMode=kRenderTransAdd)
{
    char path[128]; std::snprintf(path, sizeof(path), "sprites/ef_%s_%s.spr", effect.weapon == BeamgunLEId ? "beamgunle" : "beamgun", suffix);
    const int index = ModelIndex(path);
    if (!index || !engine.pEfxAPI || !engine.pEfxAPI->R_DefaultSprite) return;
    auto end = effect.end;
    if (auto* sprite = engine.pEfxAPI->R_DefaultSprite(end.data(), index, 30))
    {
        sprite->flags = FTENT_PERSIST | FTENT_SPRANIMATE;
        sprite->entity.curstate.scale = scale; sprite->entity.curstate.rendermode = renderMode;
        sprite->entity.curstate.renderamt = 255;
        sprite->die = engine.GetClientTime() + life;
    }
}
void Beam(const BeamEffect& effect, const std::array<float, 3>& start, const std::array<float, 3>& end, float width, float life)
{
    char path[128]; std::snprintf(path, sizeof(path), "sprites/ef_%s_charge_shootA.spr", effect.weapon == BeamgunLEId ? "beamgunle" : "beamgun");
    int index{};
    auto* sprite=engine.CL_LoadModel?engine.CL_LoadModel(path,&index):nullptr;
    if(!sprite || sprite->type!=mod_sprite || sprite->numframes<1)return;
    auto a = start, b = end;
    // Original callback reads attachment0 (+0xc94) of its selected render
    // entity. Local first-person uses the viewmodel, remote uses the player.
    auto* local=engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
    auto* entity=local && local->index==effect.owner && !CameraIsThirdPerson() && engine.GetViewModel ?
        engine.GetViewModel() : engine.GetEntityByIndex(effect.owner);
    if(entity && entity->model && std::any_of(std::begin(entity->attachment[0]),std::end(entity->attachment[0]),[](float v){return v!=0;}))
        std::copy_n(entity->attachment[0],3,a.begin());
    QueueWeaponBeam(sprite,a,b,width,life,20,40);
}
void Sound(const BeamEffect& effect, const char* name, const std::array<float,3>& point, int channel=0, int flags=0, bool randomPitch=false)
{
    auto origin=point;
    if(engine.pEventAPI && engine.pEventAPI->EV_PlaySound)
        engine.pEventAPI->EV_PlaySound(effect.owner,origin.data(),channel,name,1,.52f,flags,
            randomPitch && engine.pfnRandomLong ? engine.pfnRandomLong(94,109) : 100);
    else if(engine.pfnPlaySoundByNameAtLocation)
        engine.pfnPlaySoundByNameAtLocation(const_cast<char*>(name),1,origin.data());
}
void WingmanTracers(const BeamEffect& effect)
{
    auto* owner=engine.GetEntityByIndex(effect.owner);
    if(!owner || !engine.CL_LoadModel)return;
    char path[128];std::snprintf(path,sizeof(path),"sprites/ef_%s_wingman.spr",effect.weapon==BeamgunLEId?"beamgunle":"beamgun");
    int index{};auto* sprite=engine.CL_LoadModel(path,&index);if(!sprite)return;
    const double now=engine.GetClientTime();
    const float yaw=owner->angles[1]*0.01745329252f;
    for(int i=0;i<effect.count;++i)
    {
        auto* target=engine.GetEntityByIndex(effect.targets[i]);if(!target || !target->model)continue;
        auto start=effect.origin;
        const float side=tracerSide[effect.owner]?-10.f:10.f;
        tracerSide[effect.owner]=!tracerSide[effect.owner];
        start[0]-=std::sin(yaw)*side;start[1]+=std::cos(yaw)*side;start[2]+=40;
        std::array<float,3> velocity{};float distance=0;
        for(int n=0;n<3;++n){velocity[n]=target->origin[n]-start[n];distance+=velocity[n]*velocity[n];}
        distance=std::sqrt(distance);if(distance<.01f)continue;
        for(auto& v:velocity)v*=2000/distance;
        auto slot=std::find_if(tracers.begin(),tracers.end(),[&](const Tracer& t){return !t.sprite || now<t.birth || now>=t.birth+t.life;});
        if(slot!=tracers.end())*slot={sprite,start,velocity,now,distance/2000};
        if(i<2)Sound(effect,"weapons/beamgun-5.wav",start,0,0x800,true);
    }
}
int ReceiveEffect(const char*, int size, void* data)
{
    BeamEffect effect;
    if (!data || size != BeamEffectBytes || !DecodeBeamEffect({static_cast<const std::byte*>(data), std::size_t(size)}, effect))
    { ++rejectedEffects; return 0; }
    ++effectMessages;
    const char* sound = nullptr;
    if (effect.mode == 0)
    {
        sound = "weapons/beamgun-1.wav";
        if (effect.phase == 1) { Impact(effect, "shootA_hit", 1.2f); Sound(effect,"weapons/beamgun-1_exp1.wav",effect.end); }
        else if (effect.phase == 4) { Beam(effect, effect.origin, effect.end, 40, 0.5f); Impact(effect, "chargeshootAhit", 1.8f); Sound(effect,"weapons/beamgun-1_exp2.wav",effect.end); }
    }
    else if (effect.mode == 1) { EffectModel(effect, "shootB", 0.2f, true); sound = "weapons/beamgun-3.wav"; }
    else if (effect.mode == 2)
    {
        EffectModel(effect, "shootB2_landx", 1.03f, false);
        if(effect.phase==1)
        {
            EffectModel(effect,"shootB2_exp",.4f,false,true,.8f);
            Impact(effect,"shootB2_exp2",.8f,.4f,kRenderTransAlpha);
            Sound(effect,"weapons/beamgun-2.wav",effect.end,0,0,true);
        }
    }
    else if (effect.mode == 3)
    { Beam(effect, effect.origin, effect.end, 40, 0.5f); Impact(effect, "chargeshootAhit", 2.7f); sound = "weapons/beamgun-4.wav"; Sound(effect,"weapons/beamgun-4_exp.wav",effect.end); }
    else if (effect.mode == 4)
    {
        jumping[effect.owner] = effect.phase == 1 ? effectGeneration++ : 0;
        if (effect.phase == 1) { EffectModel(effect, "jump", std::numeric_limits<float>::max(), true); sound = "weapons/beamgun_jump.wav"; }
        else if (effect.phase == 3) { EffectModel(effect, "jump_land", 1.37f, true); sound = "weapons/beamgun_jump_end.wav"; }
    }
    else if (effect.mode == 5)
    {
        WingmanTracers(effect);
    }
    else if (effect.mode == 6) { EffectModel(effect, "shootB2_land", 1.37f, true); }
    if (sound) Sound(effect,sound,effect.origin,effect.mode==0?1:0);
    return 1;
}
void LoadSprites()
{
    screen.iSize = sizeof(screen); engine.pfnGetScreenInfo(&screen);
    constexpr int left[]{0,23,47,70,95,119,144,169,192,216};
    const int font = engine.pfnSPR_Load("sprites/csol/640hud7_v2.spr");
    for (int i = 0; i < 10; ++i) digits[i] = {font, {left[i],left[i]+20,0,25}};
    // The native HUD supplies its 320-resolution font on small viewports.
    // Keep the CSO atlas fallback if that legacy font is absent.
    if (screen.iWidth < 640)
    {
        int count = 0;
        auto* list = engine.pfnSPR_GetList("sprites/hud.txt", &count);
        Sprite lowResolution[10]{};
        for (int i = 0; list && i < count; ++i) if (list[i].iRes == 320)
            for (int digit = 0; digit < 10; ++digit)
            {
                char name[24]; std::snprintf(name, sizeof(name), "number_%d", digit);
                if (std::strcmp(list[i].szName, name)) continue;
                char path[160]; std::snprintf(path, sizeof(path), "sprites/%s.spr", list[i].szSprite);
                lowResolution[digit] = {engine.pfnSPR_Load(path), list[i].rc};
            }
        if (std::all_of(std::begin(lowResolution), std::end(lowResolution), [](const Sprite& digit){return digit.handle != 0;}))
            std::copy(std::begin(lowResolution), std::end(lowResolution), std::begin(digits));
    }
    ammo = {engine.pfnSPR_Load("sprites/csol/640hud266_v2.spr"), {1,25,231,255}};
    energy = {engine.pfnSPR_Load("sprites/csol/640hud224.spr"), {49,73,231,255}};
}
void Number(int value, int x, int y, bool blue = false)
{
    char text[16]; std::snprintf(text, sizeof(text), "%d", std::clamp(value, 0, 9999));
    const int width = digits[0].rect.right - digits[0].rect.left;
    x += std::max(0, 3 - int(std::strlen(text))) * width;
    for (const char* digit = text; *digit; ++digit)
    {
        const auto& sprite = digits[*digit - '0'];
        engine.pfnSPR_Set(sprite.handle, blue ? 114 : 255, blue ? 197 : 160, blue ? 255 : 0);
        engine.pfnSPR_DrawAdditive(0, x, y, &sprite.rect); x += width;
    }
}
}

void RegisterWeaponEffect(tempent_s* entity)
{
    RegisterEffect(entity,false);
}
void QueueWeaponBeam(model_t* sprite, const std::array<float,3>& start,
    const std::array<float,3>& end, float width, float life, float brightness, int fps)
{
    if(!sprite || sprite->type!=mod_sprite || sprite->numframes<1 || !engine.GetClientTime)return;
    const double now=engine.GetClientTime();
    const auto limit=chargedBeams.begin()+WeaponBeams;
    auto slot=std::find_if(chargedBeams.begin(),limit,[&](const ChargedBeam& beam){
        return !beam.sprite || now>=beam.die;
    });
    if(slot!=limit)*slot={sprite,start,end,float(now),float(now+life),width,brightness,fps};
}

void ResetLaserBeams()
{
    std::fill(chargedBeams.begin()+WeaponBeams,chargedBeams.end(),ChargedBeam{});
    nextLaser={};
}

void QueueLaserBeam(model_t* sprite, const std::array<float,3>& start,
    const std::array<float,3>& end, float width, bool local)
{
    if (!sprite || sprite->type!=mod_sprite || sprite->numframes!=20 || !engine.GetClientTime) return;
    const float now=float(engine.GetClientTime());
    auto& next=nextLaser[local];
    const auto index=WeaponBeams+(local ? LaserBeams : 0)+next;
    next=(next+1)%LaserBeams;
    chargedBeams[index]={sprite,start,end,now,now+.5f,width,20,40};
}

void InitializeBeamgun() { engine.pfnHookUserMsg(BeamEffectMessage, ReceiveEffect); }
void ResetBeamgun() { ForgetEffects();current = {}; predicted = {}; predictedReserve = 0; havePrediction = false; jumping = {}; presentedWeapon = presentedModel = 0; tracerSide = {}; tracers = {}; chargedBeams = {}; }
void BeamgunVideoInit() { ForgetEffects();ResetBeamScope(); for (auto& digit : digits) digit = {}; ammo = energy = {}; screen = {}; jumping = {}; tracers = {}; tracerSide = {}; chargedBeams = {}; }
unsigned BeamEffectIdentity(const cl_entity_t* entity)
{
    const double now=engine.GetClientTime();
    for(const auto& effect:ownedEffects)if(effect.temp && &effect.temp->entity==entity && Owns(effect,now))return effect.generation;
    return 0;
}
void PruneBeamEffects()
{
    const double now=engine.GetClientTime();
    for(auto& effect:ownedEffects)if(effect.temp && !Owns(effect,now))
    {ForgetSceneEntity(&effect.temp->entity);effect={};}
}
void ReceiveBeamgunState(const WeaponCurrent& value)
{
    if (current.id != value.id || !value.state) presentedWeapon = presentedModel = 0;
    current = value; havePrediction = false;
}

int BeamgunViewSkin(const cl_entity_t* entity)
{
    if (!entity || !entity->model || !current.state || !BeamWeaponId(current.id)) return -1;
    const char* expected = current.id == BeamgunLEId ? "models/v_beamgunle.mdl" : "models/v_beamgun.mdl";
    if (_stricmp(entity->model->name, expected)) return -1;
    const int value = havePrediction && engine.pfnGetCvarFloat("cl_lw") != 0 ? predicted.energy : current.secondary;
    return value >= 100 ? 1 : 0;
}

void DrawBeamgunTracers()
{
    auto* api=engine.pTriAPI;
    if(!api)return;
    const double now=engine.GetClientTime();
    bool drawing=false;
    // Read the current render view once. Renderer supplies these cached
    // matrices through TriAPI; no synchronous GL matrix query is needed.
    if(api->GetMatrix && std::any_of(chargedBeams.begin(),chargedBeams.end(),[](const auto& b){return b.sprite!=nullptr;}))
    {
        float world[16]{},projection[16]{},matrix[16]{};
        api->GetMatrix(GL_MODELVIEW_MATRIX,world);api->GetMatrix(GL_PROJECTION_MATRIX,projection);
        for(int column=0;column<4;++column)for(int row=0;row<4;++row)for(int k=0;k<4;++k)
            matrix[column*4+row]+=world[column*4+k]*projection[k*4+row];
        const BeamPoint right{world[0],world[4],world[8]},up{world[1],world[5],world[9]};
        const auto project=[&](const BeamPoint& point){
            std::array<float,2> screen{};
            const float w=point[0]*matrix[3]+point[1]*matrix[7]+point[2]*matrix[11]+matrix[15];
            const float reciprocal=w!=0 ? float(1.0/double(w)) : 1.f;
            for(int n=0;n<2;++n){screen[n]=point[0]*matrix[n]+point[1]*matrix[4+n]+point[2]*matrix[8+n]+matrix[12+n];screen[n]*=reciprocal;}
            return screen;
        };
        for(auto& beam:chargedBeams)
        {
            if(!beam.sprite)continue;
            if(now>=beam.die){beam={};continue;}
            if(now<beam.birth)continue;
            // The engine advances frequency once per render frame. Secondary
            // views must use the same age, rather than consume the fade again.
            if(beam.lastFrame!=now){beam.frequency+=std::max(0.f,view.frametime);beam.lastFrame=now;}
            const float duration=float(double(beam.die)-now+beam.frequency);
            const float fade=duration>0 ? 1.f-beam.frequency/duration : 0.f;
            // Original 0x200 measures each animation from its own creation time.
            const int frame=int((now-double(beam.birth))*beam.fps)%beam.sprite->numframes;
            if(!api->SpriteTexture(beam.sprite,frame))continue;
            api->RenderMode(kRenderTransAdd);api->CullFace(TRI_NONE);api->Begin(TRI_QUADS);
            EmitBeamStrip(beam.start,beam.end,beam.width,right,up,project,[&](const BeamVertex& vertex){
                // CSO's fixed-function GL clamps primary color before texture
                // modulation; the host's shader-based TriAPI keeps HDR floats.
                api->Color4f(1,1,1,std::clamp(beam.brightness*fade*vertex.shade,0.f,1.f));
                api->TexCoord2f(vertex.u,vertex.v);
                api->Vertex3f(vertex.position[0],vertex.position[1],vertex.position[2]);
            });
            api->End();drawing=true;
        }
    }
    for(auto& tracer:tracers)
    {
        if(!tracer.sprite)continue;
        const double age=now-tracer.birth,remaining=tracer.life-age;
        if(age<0 || remaining<=0){tracer={};continue;}
        std::array<float,3> start{},end{},screenStart{},screenEnd{};
        // Original type12: length=min(remaining,0.1)*ramp(0.4), then
        // trim the first25%. Width table5 * allocator width multiplier1.
        const float length=float(std::min(remaining,.1)*.4);
        for(int n=0;n<3;++n){start[n]=tracer.start[n]+tracer.velocity[n]*float(age);end[n]=start[n]+tracer.velocity[n]*length;start[n]+=(end[n]-start[n])*.25f;}
        if(api->WorldToScreen(start.data(),screenStart.data()) || api->WorldToScreen(end.data(),screenEnd.data()))continue;
        const float dx=screenEnd[0]-screenStart[0],dy=screenEnd[1]-screenStart[1];
        const float distance=std::hypot(dx,dy);if(distance<1e-6f)continue;
        std::array<float,3> normal{};
        for(int n=0;n<3;++n)normal[n]=5*(view.up[n]*dx-view.right[n]*dy)/distance;
        if(!api->SpriteTexture(tracer.sprite,0))continue;
        api->RenderMode(kRenderTransAdd);api->CullFace(TRI_NONE);api->Color4f(1,1,1,1);
        api->Begin(TRI_QUADS);
        for(int c=0;c<4;++c)
        {
            const auto& center=c==1||c==2?end:start;
            const float sign=c<2?1.f:-1.f;
            api->TexCoord2f(c==1||c==2?1.f:0.f,c>=2?1.f:0.f);
            api->Vertex3f(center[0]+sign*normal[0],center[1]+sign*normal[1],center[2]+sign*normal[2]);
        }
        api->End();drawing=true;
    }
    if(drawing){api->RenderMode(kRenderNormal);api->CullFace(TRI_FRONT);}
}

bool PredictBeamgun(local_state_t* from, local_state_t* to, usercmd_t* cmd, int runFunctions, double time, unsigned seed)
{
    const int id = from->client.m_iId;
    if (!BeamWeaponId(id) || from->weapondata[ActiveWeaponSlot].m_iId != id || !FindWeaponDefinition(id))
    {
        if (runFunctions) { presentedWeapon = presentedModel = 0; havePrediction = false; }
        return false;
    }
    ++predictionCalls;
    const auto source = from->client;
    auto data = from->weapondata[ActiveWeaponSlot];
    auto state = ReadBeamPrediction(data);
    from->client.m_iId = 0;
    downstream.HUD_PostRunCmd(from, to, cmd, runFunctions, time, seed);
    from->client.m_iId = id; to->client.m_iId = id;
    to->client.viewmodel = source.viewmodel; to->client.weaponanim = source.weaponanim;
    to->client.m_flNextAttack = source.m_flNextAttack; to->client.iuser3 = source.iuser3;
    std::copy(std::begin(source.vuser4), std::end(source.vuser4), std::begin(to->client.vuser4));
    to->playerstate.oldbuttons = cmd->buttons;
    const PredictedMagazine magazine{to->client.vuser4[1], enchantPrediction.FreeReload(data.m_iId)};
    bool animated = false;
    const auto apply = [&](const BeamAction& action) {
        if (action.animation >= 0)
        {
            to->client.weaponanim = action.animation;
            animated = true;
        }
        // Movement remains server-authoritative; PM_Move has already run.
        // Predicting velocity here would be applied one command too late.
    };
    const bool alive = source.health > 0 && !source.deadflag;
    if (alive && source.m_flNextAttack <= 0)
    {
        const bool canShoot = (source.iuser3 & 1) && !(source.iuser3 & 2);
        // Match ItemPostFrame before its native reload transfer. A held pair
        // becomes eligible on the first command that starts out of reload.
        if (canShoot) apply(state.ExpireCharge());
        const auto full = canShoot ? state.FullCharge(cmd->buttons) : BeamAction{};
        if (state.reloading)
        {
            magazine.Load(state.clip, 80);
            state.reloading = false;
        }
        if (canShoot)
        {
            if (full.attack != BeamAttack::None) apply(full);
            else
            {
                apply(state.DelayedAttack());
                if (state.dive != BeamDive::None)
                    apply(state.UpdateDive((source.flags & FL_ONGROUND) != 0, from->playerstate.movetype));
                else if ((cmd->buttons & IN_ATTACK2) && state.nextSecondary <= 0) apply(state.Secondary());
                else if ((cmd->buttons & IN_ATTACK) && state.nextPrimary <= 0)
                {
                    const auto action = state.Primary(true);
                    if (action.attack == BeamAttack::Primary || action.attack == BeamAttack::ChargedPrimary)
                    {
                        state.nextPrimary = MasteryShotTime(data, state.nextPrimary);
                        state.nextSecondary = MasteryShotTime(data, state.nextSecondary);
                    }
                    apply(action);
                }
                else if (((cmd->buttons & IN_RELOAD) || (!state.clip && !(cmd->buttons & (IN_ATTACK|IN_ATTACK2)))) &&
                    state.clip < 80 && magazine.Available() && state.nextPrimary < 0 && state.pending == BeamPending::None)
                {
                    const int animation = state.ReloadAnimation(); state.reloading = true;
                    to->client.m_flNextAttack = MasteryReloadTime(data, 2.3f); apply(state.ReloadStarted(true));
                    to->client.weaponanim = animation;
                    animated = true;
                }
                else apply(state.Idle());
            }
        }
    }
    if (runFunctions && alive)
    {
        auto* model = engine.GetViewModel ? engine.GetViewModel() : nullptr;
        const int animation = to->client.weaponanim;
        // DefaultDeploy may skip SVC_WEAPONANIM for a predicting client. Stock
        // prediction cannot deploy our extended ID; present its authoritative
        // sequence on entry/model change and explicit predicted actions. The
        // render state's sequence is committed later, so it is not a signal
        // to restart an animation on another user command.
        if (animation >= BeamIdle && animation <= BeamChargeDraw &&
            (animated || presentedWeapon != id || presentedModel != source.viewmodel))
            ReconcileWeaponAnimation(source.m_iId,source.viewmodel,animation,model ? model->curstate.body : 0,animated);
        presentedWeapon = id; presentedModel = source.viewmodel;
    }
    else if (runFunctions) presentedWeapon = presentedModel = 0;
    const float dt = cmd->msec / 1000.0f;
    state.Decrement(dt);
    state.nextPrimary = std::max(-0.001f, state.nextPrimary - dt);
    state.nextSecondary = std::max(-0.001f, state.nextSecondary - dt);
    state.idleTime = std::max(-0.001f, state.idleTime - dt);
    to->client.m_flNextAttack = std::max(-0.001f, to->client.m_flNextAttack - dt);
    WriteBeamPrediction(state, data); to->weapondata[ActiveWeaponSlot] = data;
    if (runFunctions) { predicted = state; predictedReserve = int(to->client.vuser4[1]); havePrediction = true; }
    return true;
}

bool BeamgunSecondaryAmmoVisible(int hidden, int intermission)
{
    if (current.id!=ActiveWeaponHudId() || !BeamWeaponId(current.id) || !current.state || (hidden & 5) || intermission || view.health <= 0 || view.spectator ||
        engine.pfnGetCvarFloat("hud_draw") == 0) return false;
    return (havePrediction && engine.pfnGetCvarFloat("cl_lw") != 0 ? predicted.energy : current.secondary) > 0;
}
WeaponCurrent BeamgunHudState()
{
    auto value=current;
    if (havePrediction && engine.pfnGetCvarFloat("cl_lw")!=0)
    {value.clip=predicted.clip;value.reserve=predictedReserve;value.secondary=predicted.energy;}
    return value;
}
void DrawBeamgunHUD(int hidden, int intermission, bool drawAmmo)
{
    if (current.id!=ActiveWeaponHudId() || !BeamWeaponId(current.id) || !current.state || (hidden & 5) || intermission || view.health <= 0 || view.spectator ||
        engine.pfnGetCvarFloat("hud_draw") == 0) return;
    if (!digits[0].handle) LoadSprites();
    if (!(hidden & 64)) DrawBeamScope(current.id, screen.iWidth, screen.iHeight,
        havePrediction && predicted.Charged() ? predicted.chargeTime / (predicted.charge == BeamCharge::Beta ? 7.f : 2.5f) : 0);
    if (!drawAmmo) return;
    if (!digits[0].handle || !ammo.handle || !energy.handle) return;
    const bool usePrediction = havePrediction && engine.pfnGetCvarFloat("cl_lw") != 0;
    const int clip = usePrediction ? predicted.clip : current.clip;
    const int sync = usePrediction ? predicted.energy : current.secondary;
    const int width = digits[0].rect.right - digits[0].rect.left;
    const int height = digits[0].rect.bottom - digits[0].rect.top;
    const int iconWidth = ammo.rect.right - ammo.rect.left;
    const int y = screen.iHeight - height - height / 2;
    const bool infinite = CharacterSkillInfiniteAmmoFor(current.id);
    const int shift = infinite ? std::max(0,72 - 3 * width) : 0;
    const int x = screen.iWidth - 8 * width - iconWidth - shift;
    const int dividerX = x + 3 * width + width / 2;
    const int dividerWidth = width / 10;
    const int reserveX = dividerX + dividerWidth + width / 2;
    const int ammoX = reserveX + 3 * width + shift;
    Number(clip, x, y);
    if (!infinite || !DrawCharacterSkillInfiniteAmmo(current.id,ammoX,y,255,160,0))
        Number(usePrediction ? predictedReserve : current.reserve, reserveX, y);
    engine.pfnFillRGBA(dividerX, y, dividerWidth, height, 255, 160, 0, 255);
    engine.pfnSPR_Set(ammo.handle, 255, 160, 0);
    engine.pfnSPR_DrawAdditive(0, ammoX, y - (ammo.rect.bottom - ammo.rect.top) / 8, &ammo.rect);
    if (sync > 0)
    {
        const int energyX = screen.iWidth - 4 * width - (energy.rect.right - energy.rect.left);
        const int energyY = y - height - height / 4;
        Number(sync, energyX, energyY, true);
        engine.pfnSPR_Set(energy.handle, 114, 197, 255);
        engine.pfnSPR_DrawAdditive(0, energyX + 3 * width, energyY - (energy.rect.bottom - energy.rect.top) / 8, &energy.rect);
    }
    ++draws;
}
void BeamgunDiagnostics(std::ostream& output)
{
    output << ",\"beamgun\":{\"active\":" << current.id << ",\"energy\":" << current.secondary
        << ",\"predictionCalls\":" << predictionCalls << ",\"draws\":" << draws
        << ",\"charge\":" << int(predicted.charge) << ",\"chargeTime\":" << predicted.chargeTime
        << ",\"effects\":" << effectMessages << ",\"rejected\":" << rejectedEffects << '}';
}
}

namespace csol::client {
namespace {
void UpdateModuleHud(hud_style::WeaponState& result)
{
    const auto beam=BeamgunHudState();
    if(beam.state && beam.id==result.id)
    {result.clip=beam.clip;result.reserve=beam.reserve;result.secondary=beam.secondary;}
}
constexpr int ModuleIds[]{BeamgunId,BeamgunLEId};
constinit const WeaponModule Module{
    .ids=ModuleIds,.order=10,
    .initialize=InitializeBeamgun,.reset=ResetBeamgun,.videoInit=BeamgunVideoInit,
    .receive=ReceiveBeamgunState,.predict=PredictBeamgun,.diagnostics=BeamgunDiagnostics,
    .hudState=UpdateModuleHud,.secondaryVisible=BeamgunSecondaryAmmoVisible,.drawHud=DrawBeamgunHUD};
const WeaponModuleRegistration Registration{Module};
}
}
