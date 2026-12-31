// SPDX-License-Identifier: GPL-3.0-or-later
#include "runtime.hpp"
#include "rooms/lobby_ui.hpp"
#include "weapons/guest_cof.hpp"
#include "weapons/guest_cof_input.hpp"
#include "weapons/guest_cof_viewmodel.hpp"
#include "weapons/guest_cof_control.hpp"
#include "weapons/guest_cof_decals.hpp"
#include "weapons/guest_cof_resources.hpp"
#include "weapons/guest_cof_ironsight.hpp"
#include "weapons/guest_cof_effects.hpp"
#include "weapons/guest_cof_muzzle.hpp"
#include "weapons/guest_cof_admission.hpp"
#include "weapons/guest_cof_audio.hpp"
#include "weapons/guest_cof_particles.hpp"
#include "resource_refresh.hpp"
#include "user_message_chain.hpp"
#include "command_chain.hpp"
#include "hd_spray.hpp"
#include "weapons/weapons.hpp"
#include "weapons/soulreaperex.hpp"
#include "weapons/sniper_scope_host.hpp"
#include "weapons/melee.hpp"
#include "shared_random.hpp"
#include "scenario/monsters/monster_impact.hpp"
#include "hud_style.hpp"
#include "camera.hpp"
#include "weapons/projectiles.hpp"
#include "weapons/guest_cof_light_equipment.hpp"
#include "scenario/core/death_notices.hpp"
#include "weapons/weapon_inventory.hpp"
#include "weapons/weapon_switch.hpp"
#include "characters.hpp"
#include "player_animation.hpp"
#include "sequence_guard.hpp"
#include "overlay_layers.hpp"
#include "crash_recorder.hpp"
#include "studio_event_context.hpp"
#include <ostream>
#include <sstream>
#include <iomanip>
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include "stock_hands.hpp"
#include "scenario/core/status_icons.hpp"
#include "scenario/core/wall_status.hpp"
#include "scenario/core/ze_counter_hud.hpp"
#include "scenario/core/mount_weapon.hpp"
#include "buy_menu.hpp"
#include "scenario/core/damage_display.hpp"
#include "scenario/core/scenario_music.hpp"
#include "scenario/core/scenario_music_program.hpp"
#include "scenario/core/scenario_map_vote.hpp"
#include "scenario/core/scenario_kill.hpp"
#include "scenario/core/scenario_effects.hpp"
#include "character_skill_effects.hpp"
#include "character_skill_display.hpp"
#include "scenario/core/scenario_smoke.hpp"
#include "weapons/balrog11_flame.hpp"
#include "render_settings.hpp"
#include "scenario/monsters/elite_visuals.hpp"
#include "scenario/monsters/frozen_death.hpp"
#include "scenario/monsters/frozen_smoke.hpp"
#include "scenario/core/scenario_upgrades.hpp"
#include "scenario/core/scenario_abilities.hpp"
#include "scenario/core/human_kick.hpp"
#include "scenario/core/challenge_phase.hpp"
#include "scenario/core/challenge_environment.hpp"
#include "scenario/core/body_stains.hpp"
#include "scenario/core/ammo_enchant.hpp"
#include "scenario/core/loot_marker.hpp"
#include "scenario/core/siren_wave.hpp"
#include "scenario/core/siren_shock.hpp"
#include "scenario/core/night_player_lights.hpp"
#include "scenario/core/cof_movement_input.hpp"
#include "scenario/core/standalone_movement_input.hpp"
#include "scenario/core/stamina_audio.hpp"
#include "scenario/core/stamina_hud.hpp"
#include "scenario/bosses/boss_health.hpp"
#include "scenario/core/particle_effects.hpp"
#include "scenario/core/scenario_round_hud_client.hpp"
#include "scenario/core/scenario_respawn_ui.hpp"
#include "scenario/core/playerclip.hpp"
#include "scenario/core/remote_motion.hpp"
#include <entity_types.h>
#include <in_buttons.h>
#include <usercmd.h>
#include <chrono>
#include <pm_defs.h>
#include "../player_collision.hpp"
#include "../scenario/custom/sprint_prediction.hpp"

namespace csol::client
{
metahook_api_t* api{};
mh_interface_t* interfaces{};
cl_enginefunc_t engine{};
cl_exportfuncs_t downstream{};
engine_studio_api_t studio{};
r_studio_interface_t* studioInterface{};
ref_params_t view{};
bool glewReady{};
static std::vector<hook_t*> hooks;
static int (*originalDrawModel)(int);
static int (*originalDrawPlayer)(int,entity_state_t*);
static unsigned playerDraws{},playerAliases{};
static int playerSequence=-1,playerGait=-1;
static int renderedPlayerSequence=-1;
static std::string renderedPlayerLabel;
static bool animationProbe{};
struct ViewAnimationSample
{
    std::uint64_t serial{}, pending{};
    int frame{}, model{}, sequence{}, weapon{}, flags{};
    double time{};
    float animtime{};
    std::array<char,64> modelName{};
};
static std::array<ViewAnimationSample,128> viewAnimationSamples{};
static std::uint64_t viewAnimationSerial{};
static void ObserveViewAnimation(cl_entity_t* entity,int flags)
{
    if(!animationProbe || !entity || !entity->model || !engine.GetViewModel ||
        entity!=engine.GetViewModel() || !studio.GetTimes)return;
    ViewAnimationSample sample;
    double old{};
    studio.GetTimes(&sample.frame,&sample.time,&old);
    sample.serial=++viewAnimationSerial;
    sample.model=entity->curstate.modelindex;
    sample.sequence=entity->curstate.sequence;
    sample.animtime=entity->curstate.animtime;
    std::copy_n(entity->model->name,
        std::min(sizeof(entity->model->name),sample.modelName.size()-1),sample.modelName.begin());
    sample.weapon=CurrentExtendedWeapon().id;
    sample.pending=PendingWeaponAnimationSync(sample.weapon);
    sample.flags=flags;
    viewAnimationSamples[(sample.serial-1)%viewAnimationSamples.size()]=sample;
}
static cvar_t* studioBoneCache{};
static RemoteMotion remoteMotion;
static const cvar_t* remoteDelay{};
static int remoteLocal{};
static bool newMotionFrame{true};
static std::array<std::array<float,3>,3> playerPose{};
static std::array<float,3> leftHandInRight{};
static studiohdr_t* observedPlayerHeader{};
static Bones observedPlayerBones{};
static int observedPlayerFrame=-1,heldMatches{},heldErrorBone=-1,playerCacheId{},heldCacheId{};
static float heldError{};
static std::string observedPlayerName,observedHeldName;
static std::array<std::array<float,3>,MAXSTUDIOBONES> heldPose{};
static int heldBoneCount{};
static void ObserveHeldPose()
{
    if(!animationProbe || !currentStudioHeader)return;
    auto* entity=studio.GetCurrentEntity();
    if(!entity || !entity->player || entity->index!=view.playernum+1)return;
    int frame{};double now{},old{};studio.GetTimes(&frame,&now,&old);
    auto* h=static_cast<studiohdr_t*>(currentStudioHeader);
    if(h->numbones<1 || h->numbones>MAXSTUDIOBONES)return;
    const auto* matrices=reinterpret_cast<const Bones*>(studio.StudioGetBoneTransform());
    auto* player=studio.SetupPlayerModel(entity->index-1);
    if(player && studio.Mod_Extradata(player)==h) {
        observedPlayerHeader=h;observedPlayerFrame=frame;observedPlayerBones=*matrices;
        const auto* bones=reinterpret_cast<mstudiobone_t*>(reinterpret_cast<char*>(h)+h->boneindex);
        int left=-1,right=-1;
        for(int i=0;i<h->numbones;++i) {
            if(!std::strncmp(bones[i].name,"Bip01 L Hand",32))left=i;
            if(!std::strncmp(bones[i].name,"Bip01 R Hand",32))right=i;
        }
        leftHandInRight={};
        if(left>=0 && right>=0)for(int a=0;a<3;++a)for(int b=0;b<3;++b)
            leftHandInRight[a]+=(*matrices)[right][b][a]*((*matrices)[left][b][3]-(*matrices)[right][b][3]);
        renderedPlayerSequence=entity->curstate.sequence;
        if(renderedPlayerSequence>=0 && renderedPlayerSequence<h->numseq) {
            const auto* sequence=reinterpret_cast<mstudioseqdesc_t*>(reinterpret_cast<char*>(h)+h->seqindex);
            renderedPlayerLabel.assign(sequence[renderedPlayerSequence].label,strnlen(sequence[renderedPlayerSequence].label,32));
        }
        observedPlayerName=player->name;playerCacheId=h->soundtable;return;
    }
    auto* held=studio.GetModelByIndex(entity->curstate.weaponmodel);
    if(!held || studio.Mod_Extradata(held)!=h || observedPlayerFrame!=frame || !observedPlayerHeader)return;
    heldMatches=0;heldError=0;heldErrorBone=-1;observedHeldName=held->name;heldCacheId=h->soundtable;heldBoneCount=h->numbones;
    const auto* pb=reinterpret_cast<mstudiobone_t*>(reinterpret_cast<char*>(observedPlayerHeader)+observedPlayerHeader->boneindex);
    const auto* wb=reinterpret_cast<mstudiobone_t*>(reinterpret_cast<char*>(h)+h->boneindex);
    for(int i=0;i<h->numbones;++i) {
        for(int a=0;a<3;++a)heldPose[i][a]=(*matrices)[i][a][3]-entity->origin[a];
        for(int j=0;j<observedPlayerHeader->numbones;++j)if(!_strnicmp(wb[i].name,pb[j].name,32)) {
            ++heldMatches;
            for(int a=0;a<3;++a)for(int b=0;b<4;++b) {
                const float delta=std::abs((*matrices)[i][a][b]-observedPlayerBones[j][a][b]);
                if(delta>heldError){heldError=delta;heldErrorBone=i;}
            }
            break;
        }
    }
}
static void ObservePlayerPose()
{
    if(!animationProbe || !currentStudioHeader || !currentStudioModel)return;
    auto* entity=studio.GetCurrentEntity();
    if(!entity || !entity->player || entity->index!=view.playernum+1 ||
        !std::string_view(currentStudioModel->name,strnlen(currentStudioModel->name,sizeof(currentStudioModel->name))).starts_with("models/player/csol") ||
        studio.Mod_Extradata(currentStudioModel)!=currentStudioHeader)return;
    auto* h=static_cast<studiohdr_t*>(currentStudioHeader);
    const auto* bones=reinterpret_cast<mstudiobone_t*>(static_cast<char*>(currentStudioHeader)+h->boneindex);
    const char* names[]{"Bip01 L Foot","Bip01 R Foot","Bip01 R Hand"};
    const auto* matrices=reinterpret_cast<const Bones*>(studio.StudioGetBoneTransform());
    for(int i=0;i<h->numbones && i<MAXSTUDIOBONES;++i)
        for(int j=0;j<3;++j)if(!std::strncmp(bones[i].name,names[j],sizeof(bones[i].name)))
            for(int a=0;a<3;++a)playerPose[j][a]=(*matrices)[i][a][3]-entity->origin[a];
}
static int StudioDrawPlayer(int flags,entity_state_t* player)
{
    try{InstallSequenceStudioGuards();}
    catch(const std::exception& e){api->SysError("CSOLSupport: studio guards: %s",e.what());std::abort();}
    auto* entity=studio.GetCurrentEntity();
    if(!entity || !player || !entity->player || player->number<1 || player->number>32)
        return originalDrawPlayer(flags,player);
    const auto& state = entity->curstate;
    if (!newMotionFrame && entity->index == player->number && entity->index != remoteLocal &&
        state.movetype == MOVETYPE_WALK && !state.spectator && state.solid != SOLID_NOT &&
        !(state.effects & (EF_NOINTERP | EF_NODRAW)))
        remoteMotion.RestorePlayer(ScenarioPresentationSession(), entity->index, state.modelindex,
            state.messagenum, state.msg_time, entity->origin);
    auto* model=studio.SetupPlayerModel(player->number-1);
    const auto* minmodels=engine.pfnGetCvarPointer("cl_minmodels");
    if(!model || (minmodels && minmodels->value!=0) ||
        !std::string_view(model->name,strnlen(model->name,sizeof(model->name))).starts_with("models/player/csol"))
    {
        ObserveStudioEventSequence(entity,model,flags);
        return originalDrawPlayer(flags,player);
    }
    ++playerDraws;playerSequence=entity->curstate.sequence;playerGait=player->gaitsequence;
    if(!studioBoneCache)studioBoneCache=engine.pfnGetCvarPointer("r_studio_bone_caches");
    PlayerBoneCacheScope boneCache(studioBoneCache);
    PlayerSequenceScope sequence(static_cast<studiohdr_t*>(studio.Mod_Extradata(model)),entity,player);
    if(sequence.Mapped())++playerAliases;
    ObserveStudioEventSequence(entity,model,flags);
    return originalDrawPlayer(flags,player);
}
void PlayerAnimationDiagnostics(std::ostream& out)
{
    out<<",\"playerAnimation\":{\"draws\":"<<playerDraws<<",\"mapped\":"<<playerAliases
        <<",\"sequence\":"<<playerSequence<<",\"gait\":"<<playerGait<<",\"pose\":[";
    for(int i=0;i<3;++i){if(i)out<<',';out<<'['<<playerPose[i][0]<<','<<playerPose[i][1]<<','<<playerPose[i][2]<<']';}
    out<<"],\"leftHandInRight\":["<<leftHandInRight[0]<<','<<leftHandInRight[1]<<','<<leftHandInRight[2]
        <<"],\"renderSequence\":"<<renderedPlayerSequence<<",\"renderLabel\":\""<<renderedPlayerLabel
        <<"\",\"model\":\""<<observedPlayerName<<"\",\"held\":\""<<observedHeldName<<"\",\"matches\":"<<heldMatches
        <<",\"mergeError\":"<<heldError<<",\"errorBone\":"<<heldErrorBone<<",\"playerCache\":"<<playerCacheId<<",\"heldCache\":"<<heldCacheId
        <<",\"cacheAvailable\":"<<bool(studioBoneCache)<<",\"cacheValue\":"<<(studioBoneCache?studioBoneCache->value:-1)<<",\"heldPose\":[";
    for(int i=0;i<heldBoneCount;++i){if(i)out<<',';out<<'['<<heldPose[i][0]<<','<<heldPose[i][1]<<','<<heldPose[i][2]<<']';}out<<"]}";
    // Captured on the game thread at the studio boundary, after the engine
    // copied its animation into the view model. External memory reads can
    // otherwise pair a new model pointer with the preceding frame's sequence.
    out<<",\"viewAnimationDraws\":[";
    const auto count=std::min<std::uint64_t>(viewAnimationSerial,viewAnimationSamples.size());
    for(std::uint64_t i=0;i<count;++i)
    {
        const auto& sample=viewAnimationSamples[(viewAnimationSerial-count+i)%viewAnimationSamples.size()];
        if(i)out<<',';
        out<<"{\"serial\":"<<sample.serial<<",\"frame\":"<<sample.frame<<",\"time\":"<<sample.time
            <<",\"modelindex\":"<<sample.model<<",\"model\":"<<std::quoted(sample.modelName.data())
            <<",\"sequence\":"<<sample.sequence
            <<",\"animtime\":"<<sample.animtime<<",\"weapon\":"<<sample.weapon
            <<",\"pending\":"<<sample.pending<<",\"flags\":"<<sample.flags<<'}';
    }
    out<<']';
}
void* currentStudioHeader{};
model_t* currentStudioModel{};
static void (*originalSetHeader)(void*);
static void (*originalSetRenderModel)(model_t*);
static void (*originalDrawPoints)();
static void SetStudioHeader(void* header){currentStudioHeader=header;originalSetHeader(header);}
static void SetStudioModel(model_t* model){currentStudioModel=model;originalSetRenderModel(model);}
static void StudioDrawPoints()
{
    CofLightEquipmentPose(studio.GetCurrentEntity(),currentStudioModel,currentStudioHeader);
    ObservePlayerPose();
    ObserveHeldPose();
    if (GuestCofViewFlashPending())
        ObserveGuestCofViewMuzzle(studio.GetCurrentEntity(),currentStudioModel,currentStudioHeader,
            reinterpret_cast<const float (*)[3][4]>(studio.StudioGetBoneTransform()));
    if(GuestCofMuzzleWorldPending())
        GuestCofMuzzleWorldPoints(studio.GetCurrentEntity(),currentStudioModel,currentStudioHeader,
            reinterpret_cast<const float (*)[3][4]>(studio.StudioGetLightTransform()));
    if(!DrawWorldWeaponPoints(originalDrawPoints))originalDrawPoints();
}

void* Resolve(const char* name, mh_gamesymbol_kind_t kind)
{
    void* address{};
    const auto status=api->ResolveGameSymbol(api->GetEngineBase(),name,kind,&address);
    if(status!=MH_GAMESYMBOL_OK || !address) throw std::runtime_error(std::string("unavailable matched engine symbol: ")+name);
    return address;
}
hook_t* Hook(void* address, void* replacement, void** original)
{
    auto* hook=api->InlineHook(address,replacement,original);
    if(!hook) throw std::runtime_error("cannot install CSOL engine hook");
    hooks.push_back(hook);
    return hook;
}
void RemoveHook(hook_t* hook)
{
    const auto found=std::find(hooks.begin(),hooks.end(),hook);
    if(found==hooks.end())return;
    api->UnHook(hook);hooks.erase(found);
}
void RemoveHooks()
{
    for(auto it=hooks.rbegin();it!=hooks.rend();++it) api->UnHook(*it);
    hooks.clear();
}
static int StudioDrawModel(int flags)
{
    try{InstallSequenceStudioGuards();}
    catch(const std::exception& e){api->SysError("CSOLSupport: studio guards: %s",e.what());std::abort();}
    auto* entity=studio.GetCurrentEntity();
    // CSOL StudioDrawModel 02ACA9BD: scoped viewmodels with weapon flag 0x80
    // skip both render/events before any temporary hand or material changes.
    if(ShouldHideWeaponViewmodel(entity))return 0;
    const float rate = ViewmodelReloadRate(entity);
    // Renderer prepares the view entity independently for the events and
    // render passes. Both passes must use the same animation clock.
    struct ViewmodelRate
    {
        cl_entity_t* entity;
        float previous{};
        explicit ViewmodelRate(cl_entity_t* model, float rate) : entity(rate == 1.0f ? nullptr : model)
        {
            if (entity)
            {
                previous = entity->curstate.framerate;
                entity->curstate.framerate *= rate;
            }
        }
        ~ViewmodelRate() { if (entity) entity->curstate.framerate = previous; }
    } viewmodelRate(entity, rate);
    GuestCofViewmodelScope guestHand(entity,flags);
    GuestCofPrepareStudioModel(entity,ActiveWeaponHudId());
    PrepareMeleeEffectDraw(entity);
    ObserveViewAnimation(entity,flags);
    ObserveStudioEventSequence(entity,entity?entity->model:nullptr,flags);
    int drawn = 0;
    try { drawn = entity && DrawModel(entity,flags,originalDrawModel); }
    catch(const std::exception& e){engine.Con_Printf("CSOLSupport: %s\n",e.what());}
    if (!drawn)
    {
        NativeHandFrameGrid(entity);
        drawn = originalDrawModel(flags);
    }
    if (GuestCofViewFlashPending()) DrawGuestCofViewFlash(entity, flags, drawn);
    return drawn;
}
static int GetStudioInterface(int version,r_studio_interface_t** result,engine_studio_api_t* functions)
{
    InstallChallengeEnvironmentStudio(functions);
    // The client and earlier plugins copy this public table. Track the actual
    // studio context; currententity can be a brush at PostScene time.
    if(functions->StudioSetHeader!=SetStudioHeader){originalSetHeader=functions->StudioSetHeader;functions->StudioSetHeader=SetStudioHeader;}
    if(functions->SetRenderModel!=SetStudioModel){originalSetRenderModel=functions->SetRenderModel;functions->SetRenderModel=SetStudioModel;}
    if(functions->StudioDrawPoints!=StudioDrawPoints){originalDrawPoints=functions->StudioDrawPoints;functions->StudioDrawPoints=StudioDrawPoints;}
    const int accepted=downstream.HUD_GetStudioModelInterface(version,result,functions);
    if(accepted && result && *result)
    {
        studio=*functions; studioInterface=*result;
        if(studioInterface->StudioDrawPlayer!=StudioDrawPlayer) {
            originalDrawPlayer=studioInterface->StudioDrawPlayer;
            studioInterface->StudioDrawPlayer=StudioDrawPlayer;
        }
        if(studioInterface->StudioDrawModel!=StudioDrawModel)
        {
            originalDrawModel=studioInterface->StudioDrawModel;
            studioInterface->StudioDrawModel=StudioDrawModel;
        }
    }
    return accepted;
}
static void ScenarioHudInfo()
{
    std::ostringstream report;
    ScenarioUpgradesDiagnostics(report);
    ScenarioAbilitiesDiagnostics(report);
    HumanKickDiagnostics(report);
    ChallengePhaseDiagnostics(report);
    ChallengeEnvironmentDiagnostics(report);
    CofMovementInputDiagnostics(report);
    StandaloneMovementInputDiagnostics(report);
    StaminaHudDiagnostics(report);
    AmmoEnchantDiagnostics(report);
    ScenarioMapVoteDiagnostics(report);
    BossHealthDiagnostics(report);
    ScenarioRoundHudDiagnostics(report);
    ScenarioRespawnUiDiagnostics(report);
    FrozenSmokeDiagnostics(report);
    ParticleEffectsDiagnostics(report);
    MountWeaponDiagnostics(report);
    HudStyleDiagnostics(report);
    // The engine truncates a single long console print before the map vote
    // and money diagnostics. Keep this work on the explicit info command.
    auto text = report.view();
    while (!text.empty())
    {
        auto count = std::min<std::size_t>(text.size(), 768);
        const auto newline = text.substr(0, count).find('\n');
        if (newline != text.npos) count = newline + 1;
        engine.Con_Printf("%.*s", static_cast<int>(count), text.data());
        text.remove_prefix(count);
    }
}
static void Init()
{
    animationProbe=GetEnvironmentVariableA("CSOL_DIAGNOSTIC_PATH",nullptr,0)>0;
    viewAnimationSerial=0;
    MountResources();
    InitializeOverlayCompositor();
    InitializeDeathNotices();
    const auto messageHeads=CaptureChainedUserMessageHeads();
    const auto commandHeads=CaptureChainedCommandHeads();
    downstream.HUD_Init();
    RefreshChainedUserMessageHeads(messageHeads);
    RefreshChainedCommandHeads(commandHeads);
    studioBoneCache=engine.pfnGetCvarPointer("r_studio_bone_caches");
    remoteDelay=engine.pfnGetCvarPointer("ex_interp");
    remoteMotion.Stop();
    newMotionFrame=true;
    renderMotion = nullptr;
    roomsui::InitCommands();
    engine.pfnAddCommand("csol_info",Report);
    engine.pfnAddCommand("csol_scenario_hud_info",ScenarioHudInfo);
    InitializeScene();
    InitializeWeapons();
    InstallSniperScopeHostGuard();
    InitializeGuestCof();
    InitializeGuestCofAudio();
    InitializeGuestCofParticles();
    InitializeGuestCofControl();
    InitializeGuestCofDecals();
    InitializeGuestCofEffects();
    InitializeGuestCofRevolverEvents();
    InitializeGuestCofMuzzle();
    // Host budget; original audio and particle timing remains in the consumers.
    InitializeGuestCofResources({32, 16u * 1024u * 1024u});
    InitializeGuestCofInput();
    InitializeGuestCofViewmodel();
    InitializeGuestCofAdmission();
    InitializeWeaponInventory();
    InitializeCamera();
    InitializeProjectiles();
    InitializeCharacters();
    InitializeStatusIcons();
    InitializeWallStatus();
    InitializeZeCounterHud();
    InitializeMountWeapon();
    InitializeBuyMenu();
    InitializeScenarioMapVote();
    InitializeDamageDisplay();
    InitializeSpray();
    InitializeScenarioMusic();
    InitializeScenarioKill();
    InitializeScenarioEffects();
    InitializeRoadSupplyMarkers();
    InitializeSirenWave();
    InitializeMonsterImpact();
    InitializeCharacterSkillEffects();
    InitializeScenarioSmoke();
    InitializeBalrog11Flame();
    InitializeParticleEffects();
    InitializeRenderSettings();
    InitializeEliteVisuals();
    InitializeScenarioUpgrades();
    InitializeScenarioAbilities();
    InitializeHumanKick();
    InitializeChallengePhase();
    InitializeChallengeEnvironment();
    InitializeBodyStains();
    InitializeAmmoEnchant();
    InitializeCofMovementInput();
    InitializeStandaloneMovementInput();
    InitializeStaminaAudio();
    InitializeStaminaHud();
    InitializeBossHealth();
    InitializeScenarioRoundHud();
    InitializeScenarioRespawnUi();
    InitializePlayerClips();
    InitializeHudStyle();
}
static int VidInit()
{
    InvalidateScenarioLootMarkerResources();
    ResetBodyStains();
    AmmoEnchantVideoInit();
    InvalidateGuestCofAdmission();
    GuestCofEffectsVideoInit();
    InvalidateGuestCofMuzzle();
    GuestCofDecalsVideoInit();
    GuestCofVideoInit();
    GuestCofParticlesVideoInit();
    ResetFrozenDeath();
    ResetFrozenSmoke();
    ResetCamera();
    ResetProjectiles();
    ResetEliteVisuals();
    ClearScene();
    // A video mode change does not re-send the server's sign-on definitions.
    // Keep inventory until SynchronizeSession observes an actual session change.
    ResetNativeOverlayPaint();
    ResetScenarioRadarVideo();
    WeaponVideoInit();
    StatusIconsVideoInit();
    DamageDisplayVideoInit();
    ScenarioKillVideoInit();
    ScenarioUpgradesVideoInit();
    ScenarioAbilitiesVideoInit();
    HumanKickVideoInit();
    ChallengePhaseVideoInit();
    InvalidateStaminaHudResources();
    CharacterSkillDisplayVideoInit();
    CharacterSkillEffectsVideoInit();
    BossHealthVideoInit();
    ScenarioRoundHudVideoInit();
    ScenarioRespawnUiVideoInit();
    HudStyleVideoInit();
    const int result=downstream.HUD_VidInit();
    GuestCofResourcesVideoInit();
    return result;
}
static void HudShutdown()
{
    ResetScenarioLootMarkers();
    // Retire owned panels before downstream destroys native VGUI interfaces.
    ShutdownBuyMenu();
    ShutdownCharacters();
    ShutdownGuestCofAdmission();
    ShutdownGuestCofInput();ShutdownGuestCofViewmodel();
    ShutdownGuestCofMuzzle();
    ShutdownGuestCofDecals();ShutdownGuestCofResources();
    ShutdownGuestCofEffects();
    ShutdownGuestCofRevolverEvents();
    ShutdownGuestCofControl();
    ShutdownGuestCof();
    ShutdownGuestCofAudio();
    ShutdownGuestCofParticles();
    ShutdownWeapons();
    ResetFrozenDeath();
    ResetFrozenSmoke();
    ShutdownPlayerClips();
    ShutdownHumanKick();
    ShutdownChallengePhase();
    ShutdownChallengeEnvironment();
    ShutdownBodyStains();
    ShutdownAmmoEnchant();
    ShutdownCofMovementInput();ShutdownStandaloneMovementInput();
    ShutdownStaminaHud();
    ResetParticleEffects();
    ShutdownSpray();
    ShutdownBossHealth();
    ShutdownScenarioRoundHud();
    ShutdownScenarioRespawnUi();
    ShutdownEliteVisuals();
    ShutdownHudStyle();
    ShutdownScenarioMapVote();
    ShutdownOverlayCompositor();
    if(downstream.HUD_Shutdown)downstream.HUD_Shutdown();
    // Renderer is the outer export wrapper and removes its own studio detours
    // after this returns. Remove our later outer detours first.
    RemoveSequenceClientGuards();
}
static void Frame(double time)
{
    newMotionFrame=true;
    renderMotion = nullptr;
    SynchronizeFrameSession();
    PrepareScenarioRadar();
    if (ResourceReadsAllowed()) PrepareScenarioLootMarker();
    BodyStainsFrame();
    AmmoEnchantFrame();
    PrepareCofLightEquipment();
    GuestCofAudioFrame();
    ScenarioEffectsFrame();
    ScenarioMusicFrame();
    ScenarioKillFrame();
    ScenarioUpgradesFrame();
    ScenarioAbilitiesFrame();
    HumanKickFrame();
    ChallengePhaseFrame();
    StaminaHudFrame();
    CharacterSkillDisplayFrame();
    CharacterSkillEffectsFrame();
    BossHealthFrame();
    ScenarioRoundHudFrame();
    ScenarioRespawnUiFrame();
    if (ScenarioItemHudActive()) PrepareScenarioHudSprites();
    EliteVisualsFrame();
    Balrog11FlameFrame();
    RenderSettingsFrame();
    if(downstream.HUD_Frame)downstream.HUD_Frame(time);
    SceneFrame();
    CharacterFrame();
    StatusIconsFrame();
    DamageDisplayFrame();
    SprayFrame();
    BuyMenuFrame();
    ScenarioMapVoteFrame();
    HudStyleFrame();
    SoulFrame();
    GuestCofAdmissionFrame();
}
static void CreateMove(float frame, usercmd_t* cmd, int active)
{
    BossImpactCreateMove(active);
    CharacterCreateMove(frame, cmd, active);
    MountWeaponCreateMove(cmd, active);
    GuestCofCreateMove(cmd, active && !CharacterMenuVisible(), GuestCofAdmitted(CurrentExtendedWeapon().id));
    BuyMenuCreateMove(cmd, active);
    ScenarioMapVoteCreateMove(cmd, active);
    AmmoEnchantInput(active && cmd && (cmd->buttons & (IN_ATTACK | IN_ATTACK2)));
}
static int Redraw(float time, int intermission)
{
    ResetNativeOverlayPaint();
    CacheParticleHudTime(time);
    SetScenarioLootMarkerTime(time);
    const int result = WeaponRedraw(time, intermission);
    DrawStatusIcons(time);
    DrawWallStatus(intermission);
    PrepareZeCounterHud(intermission);
    DrawScenarioKill(time, intermission);
    DrawScenarioEffects(time, intermission);
    DrawRoadSupplyMarkers(intermission);
    DrawScenarioUpgrades(time, intermission);
    DrawScenarioAbilities(time, intermission);
    DrawHumanKick(time, intermission);
    DrawChallengePhase(intermission);
    DrawStaminaHud(intermission);
    DrawCharacterSkillDisplay(time, intermission);
    DrawBossHealth(intermission);
    DrawScenarioRoundHud(time, intermission);
    DrawScenarioRespawnUi(time, intermission);
    return result;
}
static void TxferLocalOverrides(entity_state_s* state, const clientdata_s* data)
{
    ReadLocalCofLightEquipment(data);
    ReadLocalBodyStain(state, data);
    ReadLocalAmmoEnchant(data);
    if (state && data) ObserveWeaponSwitch(*data, state->number);
    if (downstream.HUD_TxferLocalOverrides) downstream.HUD_TxferLocalOverrides(state, data);
}

static int UpdateClientData(client_data_s* data, float time)
{
    // Keep the existing session/FOV wrapper. Original CSOL schedules emitter
    // Think through HUD_UpdateClientData; HUD_Frame does not own this step.
    if(data)CacheParticleClientData(*data);
    const int result = GuestCofUpdateClientData(data, time);
    if (data) SirenShockFov(*data);
    if(ResourceReadsAllowed())UpdateParticleEmitters();
    return result;
}
static void CalcRefdef(ref_params_t* params)
{
    GuestCofParticlesViewStage(*params);
    GuestCofAudioPause(params->paused != 0);
    {
        GuestCofIronsightViewScope ironsight(*params);
        GuestCofEffectsViewScope effects(*params);
        downstream.V_CalcRefdef(params);
    }
    GuestCofForwardDisplacementViewStage(*params);
    CameraRefdef(params);
    SirenShockView(*params);
    ChallengeEnvironmentView(params->waterlevel, params->movevars);
    NightPlayerLightsView(*params);
    CofLightEquipmentView(*params);
    PresentWeaponSwitch(*params);
    view=*params;
}
static void PresentRemoteMotion(int type, cl_entity_t& entity, bool visible)
{
    if (type != ET_PLAYER && type != ET_NORMAL) return;
    if (newMotionFrame)
    {
        newMotionFrame = false;
        const auto session = ScenarioPresentationSession();
        const auto* local = session && engine.GetLocalPlayer ? engine.GetLocalPlayer() : nullptr;
        if (!local || view.paused || view.spectator || view.intermission || view.health <= 0 ||
            !remoteDelay || !engine.GetClientTime) remoteMotion.Stop();
        else
        {
            remoteLocal = local->index;
            const auto wall = std::chrono::steady_clock::now().time_since_epoch();
            remoteMotion.Begin(session, engine.GetClientTime(), std::chrono::duration<double>(wall).count(),
                remoteDelay->value);
            if (remoteMotion.Active()) renderMotion = &remoteMotion;
        }
    }
    if (!remoteMotion.Active() || entity.index <= 0) return;
    const auto& s = entity.curstate;
    const bool human = type == ET_PLAYER && entity.player && s.movetype == MOVETYPE_WALK;
    const bool monster = type == ET_NORMAL && !entity.player && s.movetype == MOVETYPE_STEP &&
        entity.model && !std::memcmp(entity.model->name, "models/player/", 14);
    if (!visible || (!human && !monster) || entity.index == remoteLocal || !entity.model ||
        s.spectator || s.solid == SOLID_NOT || (s.effects & (EF_NOINTERP | EF_NODRAW)))
    {
        remoteMotion.Forget(entity.index);
        return;
    }
    RemoteMotion::Point point;
    if (remoteMotion.Sample(entity.index, s.modelindex, s.messagenum, s.msg_time,
            {s.origin[0], s.origin[1], s.origin[2]}, point, &entity.origin[0], human))
        for (unsigned i = 0; i < 3; ++i) entity.origin[i] = point[i];
}
static int AddEntity(int type,cl_entity_t* entity,const char* name)
{
    const int visible=ProjectileAddEntity(type,entity,name);
    if (entity) PresentRemoteMotion(type, *entity, visible != 0);
    if (visible && entity)
    {
        CofLightEquipmentEntity(*entity);
        CollectScenarioLootMarker(type, *entity);
    }
    return visible;
}
static void Normal()
{
    if(downstream.HUD_DrawNormalTriangles)downstream.HUD_DrawNormalTriangles();
    DrawOwnedOpaque();
}
static void Transparent()
{
    downstream.HUD_DrawTransparentTriangles();
    DrawChallengeEnvironment();
    DrawGuestCofParticles(true);
    DrawScenarioLootMarkers(ResourceReadsAllowed());
    DrawWorldEffects();
    DrawSirenWave();
    DrawSprays();
}
static void PlayerMove(playermove_t* move, int server)
{
    if (!server && !InjectPlayerClips(*move)) return;
    if (!server && move->PM_Info_ValueForKey)
    {
        const auto* sprint = move->PM_Info_ValueForKey(move->physinfo, scenario::custom::SprintPhysicsKey);
        if (sprint && sprint[0] == '1' && !sprint[1]) scenario::custom::ApplySprintMovement(*move);
    }
    // Read only the server's current prediction data, never a local CVAR or
    // cached scoreboard team. Disconnect/map/slot changes therefore cannot
    // retain a previous server's pass-through permission.
    const auto peers = !server && !move->dead && !move->spectator && move->PM_Info_ValueForKey ?
        movement::ReadPassMask(move->PM_Info_ValueForKey(move->physinfo, movement::PassKey)) : 0;
    const movement::PlayerCollisionScope collision(*move, peers);
    downstream.HUD_PlayerMove(move, server);
}
}

void IPluginsV4::Init(metahook_api_t* api,mh_interface_t* interfaces,mh_enginesave_t*)
{
    csol::client::api=api; csol::client::interfaces=interfaces;
    csol::client::InstallCrashRecorder();
}
void IPluginsV4::LoadEngine(cl_enginefunc_t* functions)
{
    using namespace csol::client;
    engine=*functions;
    InitializeScenarioMusicProgram();
    try { InstallSequenceEngineGuards(); InstallLoaders(); InstallDamageOptions(); }
    catch(const std::exception& error)
    {
        RemoveHooks();
        api->SysError("CSOLSupport: %s",error.what());
    }
}
void IPluginsV4::LoadClient(cl_exportfuncs_t* functions)
{
    using namespace csol::client;
    try { InitializeSharedRandom(); InstallSequenceClientGuards(); }
    catch(const std::exception& error)
    {
        RemoveHooks();
        api->SysError("CSOLSupport: %s",error.what());
        std::abort();
    }
    downstream=*functions;
    functions->HUD_Init=csol::client::Init;
    functions->HUD_Shutdown=HudShutdown;
    functions->HUD_VidInit=VidInit;
    functions->HUD_Frame=Frame;
    functions->HUD_PlayerMove=PlayerMove;
    functions->HUD_AddEntity=AddEntity;
    functions->HUD_GetStudioModelInterface=GetStudioInterface;
    functions->HUD_StudioEvent=StudioEvent;
    functions->V_CalcRefdef=CalcRefdef;
    functions->HUD_UpdateClientData=UpdateClientData;
    functions->HUD_TxferLocalOverrides=TxferLocalOverrides;
    functions->HUD_DrawTransparentTriangles=Transparent;
    functions->HUD_DrawNormalTriangles=Normal;
    functions->HUD_Redraw=Redraw;
    functions->HUD_PostRunCmd=WeaponPostRunCmd;
    functions->CL_CreateMove=CreateMove;
    functions->CAM_Think=CameraThink;
    functions->CL_IsThirdPerson=CameraIsThirdPerson;
    functions->CL_CameraOffset=CameraOffsets;
}
void IPluginsV4::Shutdown(){csol::client::ShutdownSceneDiagnostics();csol::client::ShutdownCofMovementInput();csol::client::ShutdownStandaloneMovementInput();csol::client::ShutdownChallengeEnvironment();csol::client::ShutdownBodyStains();csol::client::ShutdownAmmoEnchant();csol::client::ShutdownScenarioMusic();csol::client::ShutdownStaminaHud();csol::client::ShutdownGuestCofAdmission();csol::client::ShutdownGuestCofInput();csol::client::ShutdownGuestCofViewmodel();csol::client::ShutdownGuestCofMuzzle();csol::client::ShutdownGuestCofDecals();csol::client::ShutdownGuestCofResources();csol::client::ShutdownGuestCofEffects();csol::client::ShutdownGuestCofControl();csol::client::ShutdownGuestCofParticles();csol::client::ShutdownGuestCofAudio();csol::client::ShutdownGuestCof();csol::client::ShutdownParticleEffects();csol::client::ShutdownWeapons();csol::client::ShutdownSharedRandom();csol::client::ShutdownSpray();csol::client::RemoveCrashRecorder();}
void IPluginsV4::ExitGame(int){csol::client::ShutdownSceneDiagnostics();csol::client::ShutdownCofMovementInput();csol::client::ShutdownStandaloneMovementInput();csol::client::ShutdownChallengeEnvironment();csol::client::ShutdownBodyStains();csol::client::ShutdownAmmoEnchant();csol::client::ShutdownHumanKick();csol::client::ShutdownStaminaHud();csol::client::ShutdownChallengePhase();csol::client::ShutdownGuestCofAdmission();csol::client::ShutdownGuestCofInput();csol::client::ShutdownGuestCofViewmodel();csol::client::ShutdownGuestCofMuzzle();csol::client::ShutdownGuestCofDecals();csol::client::ShutdownGuestCofResources();csol::client::ShutdownGuestCofEffects();csol::client::ShutdownGuestCofControl();csol::client::ShutdownGuestCofParticles();csol::client::ShutdownGuestCofAudio();csol::client::ShutdownGuestCof();csol::client::ShutdownParticleEffects();csol::client::ShutdownWeapons();csol::client::ShutdownSharedRandom();csol::client::ShutdownScenarioMapVote();csol::client::ShutdownHudStyle();csol::client::ShutdownEliteVisuals();csol::client::ShutdownScenarioRoundHud();csol::client::ShutdownScenarioRespawnUi();csol::client::ShutdownScenarioAbilities();csol::client::ShutdownScenarioUpgrades();csol::client::ShutdownScenarioSmoke();csol::client::ShutdownScenarioEffects();csol::client::ShutdownCharacterSkillEffects();csol::client::ShutdownScenarioKill();csol::client::ShutdownScenarioMusic();csol::client::ShutdownBuyMenu();csol::client::ShutdownDamageDisplay();csol::client::ShutdownWallStatus();csol::client::ShutdownZeCounterHud();csol::client::ShutdownStatusIcons();csol::client::ShutdownCharacters();csol::client::ShutdownOverlayCompositor();csol::client::ClearScene();csol::client::RemoveSequenceClientGuards();csol::client::RemoveHooks();csol::client::ResetSequenceOwners();}
const char* IPluginsV4::GetVersion(){return "CSOLSupport 0.1 / 2026-10-21";}
EXPOSE_SINGLE_INTERFACE(IPluginsV4,IPluginsV4,METAHOOK_PLUGIN_API_VERSION_V4);
