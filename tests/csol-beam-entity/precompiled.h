// SPDX-License-Identifier: GPL-3.0-or-later
// Engine boundary fixture. The production CBeamGun implementation is compiled
// unchanged; these services record requests, not engine physics/armor behavior.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <string>
#include <vector>
#include "../../native/csol/weapons/beamgun_effects.hpp"
using BOOL=int;
constexpr int TRUE=1,FALSE=0,PRIMARY_WEAPON_SLOT=1,FCVAR_SERVER=1,ITEM_FLAG_NOAUTOSWITCHEMPTY=1;
constexpr int MAX_ITEM_TYPES=6;
constexpr int FL_ONGROUND=512,FL_DUCKING=16384,EF_MUZZLEFLASH=2,DMG_BLAST=64,DMG_BULLET=2;
constexpr int IN_ATTACK=1,IN_ATTACK2=2048,IN_FORWARD=8,IN_BACK=16,IN_MOVELEFT=512,IN_MOVERIGHT=1024;
constexpr int BULLET_PLAYER_556MM=4,NORMAL_GUN_VOLUME=600,BRIGHT_GUN_FLASH=512;
constexpr int MSG_ALL=2,MSG_ONE=1,dont_ignore_monsters=0,DAMAGE_NO=0,CONTENTS_WATER=-3;
enum PLAYER_ANIM { PLAYER_IDLE,PLAYER_WALK,PLAYER_JUMP,PLAYER_SUPERJUMP,PLAYER_DIE,PLAYER_ATTACK1,PLAYER_ATTACK2,PLAYER_FLINCH,PLAYER_LARGE_FLINCH,PLAYER_RELOAD };
template<class T>T Q_min(T a,T b){return std::min(a,b);}template<class T>T Q_max(T a,T b){return std::max(a,b);}
struct Vector
{
    float x{},y{},z{};
    float& operator[](int i){return (&x)[i];}float operator[](int i)const{return (&x)[i];}
    Vector operator+(const Vector& b)const{return{x+b.x,y+b.y,z+b.z};}
    Vector operator-(const Vector& b)const{return{x-b.x,y-b.y,z-b.z};}
    Vector operator*(float b)const{return{x*b,y*b,z*b};}
    float Length()const{return std::sqrt(x*x+y*y+z*z);}float Length2D()const{return std::hypot(x,y);}
};
inline Vector g_vecZero;
struct entvars_s { const char* classname="";Vector origin,velocity,v_angle,punchangle;int flags=FL_ONGROUND,effects{},body{},skin{},button{},movetype=3,waterlevel{},takedamage=1,modelindex{}; };
using entvars_t=entvars_s;
inline const char* STRING(const char* value){return value;}
inline bool FStrEq(const char* a,const char* b){return std::strcmp(a,b)==0;}
template<size_t N> void Q_strlcpy(char (&out)[N],const char* in){std::snprintf(out,N,"%s",in);}
inline int Q_strcmp(const char* a,const char* b){return std::strcmp(a,b);}
struct CBaseEntity;
struct edict_t{CBaseEntity* entity;};
struct TraceResult {bool fStartSolid{};float flFraction=1;Vector vecEndPos,vecPlaneNormal;edict_t* pHit{};};
struct ItemInfo {const char *pszName{},*pszAmmo1{},*pszAmmo2{};int iMaxAmmo1{},iMaxAmmo2{},iMaxClip{},iSlot{},iPosition{},iId{},iFlags{},iWeight{};};
struct weapon_data_s {int m_iId{},m_iClip{},iuser1{},m_fInReload{},m_iWeaponState{};float m_flNextPrimaryAttack{},m_flNextSecondaryAttack{},m_flTimeWeaponIdle{},fuser1{},fuser2{},fuser3{};};
using weapon_data_t=weapon_data_s;
struct cvar_t{const char* name;const char* string;int flags;float value;void* next;};
struct Globals{float time{};int maxClients=32;Vector v_forward{1,0,0},v_right{0,1,0},v_up{0,0,1};};
inline Globals globals,*gpGlobals=&globals;
struct Rules{bool freeze{};bool IsFreezePeriod(){return freeze;}};
inline Rules rules,*g_pGameRules=&rules;
struct Hit{CBaseEntity* target;entvars_t *inflictor,*attacker;float damage;int type;};
inline std::vector<Hit> hits;
inline std::vector<CBaseEntity*> entities;
inline int bulletDamage{},bullets{},lastAnimation=-1,playerAnimation=-1;
inline Vector lastTraceStart;
inline bool primaryImpactEnabled{};
inline Vector primaryImpactPoint;
inline std::vector<csol::BeamEffect> effects;
inline bool blocked{},ready=true,damageReady=true,deployReady=true;
struct CBaseEntity
{
    entvars_t vars;entvars_t* pev=&vars;edict_t ed{this};int index=1;bool alive=true,dormant{},removed{};
    static CBaseEntity* Instance(edict_t* edict){return edict ? edict->entity : nullptr;}
    virtual ~CBaseEntity()=default;virtual BOOL IsAlive(){return alive;}
    bool IsDormant(){return dormant;}int entindex(){return index;}edict_t* edict(){return &ed;}
    virtual Vector BodyTarget(const Vector&){return pev->origin;}
    virtual BOOL TakeDamage(entvars_t* inflictor,entvars_t* attacker,float amount,int type)
    {hits.push_back({this,inflictor,attacker,amount,type});return TRUE;}
};
struct CBasePlayerWeapon;
struct CBasePlayerItem;
struct CBasePlayer:CBaseEntity
{
    char m_szAnimExtention[32]{};bool skull8{};
    int LookupSequence(const char*){return skull8?123:-1;}
    bool m_bIsDefusing{},m_bCanShoot=true,m_fWeapon=true;int m_rgAmmo[32]{},m_iTeam=1,random_seed=17;
    int m_iWeaponVolume{},m_iWeaponFlash{},m_afButtonPressed{};float m_flNextAttack{},m_flFallVelocity{};
    CBasePlayerWeapon* m_pActiveItem{};
    CBasePlayerItem* m_rgpPlayerItems[MAX_ITEM_TYPES]{};
    Vector GetGunPosition(){return pev->origin+Vector{0,0,28};}
    void SetAnimation(PLAYER_ANIM value){playerAnimation=value;}
    Vector FireBullets3(Vector& source,Vector&,float,float,int,int,int damage,float,entvars_t*,bool,int)
    {bulletDamage=damage;++bullets;source=source+Vector{128,0,0};return {};}
};
struct CBasePlayerItem:CBaseEntity
{
    CBasePlayerItem* m_pNext{};
    virtual BOOL IsWeapon(){return FALSE;}
};
struct CBasePlayerWeapon:CBasePlayerItem
{
    int m_iId{},m_iDefaultAmmo{},m_iClip{},m_iPrimaryAmmoType=1,m_iSecondaryAmmoType=2,m_iShotsFired{};
    BOOL m_fInReload{},m_fFireOnEmpty=TRUE;bool m_bDelayFire{};float m_flAccuracy{};
    float m_flNextPrimaryAttack{},m_flNextSecondaryAttack{},m_flTimeWeaponIdle{};
    CBasePlayer* m_pPlayer{};
    virtual void Spawn(){}virtual void Precache(){}virtual int GetItemInfo(ItemInfo*){return 0;}
    virtual int iItemSlot(){return 0;}virtual float GetMaxSpeed(){return 260;}
    virtual BOOL UseDecrement(){return FALSE;}virtual BOOL CanDeploy(){return TRUE;}virtual BOOL IsUseable(){return TRUE;}
    virtual BOOL Deploy(){return TRUE;}virtual void Holster(int=0){}virtual int AddToPlayer(CBasePlayer* p){m_pPlayer=p;p->m_rgpPlayerItems[1]=this;return 1;}
    BOOL IsWeapon()override{return TRUE;}virtual void Drop(){removed=true;}virtual void Kill(){removed=true;}
    virtual void PrimaryAttack(){}virtual void SecondaryAttack(){}virtual void Reload(){}virtual void WeaponIdle(){}
    virtual void ItemPostFrame()
    {
        if(m_fInReload&&m_pPlayer->m_flNextAttack<=0){const int n=std::min(80-m_iClip,m_pPlayer->m_rgAmmo[m_iPrimaryAmmoType]);m_iClip+=n;m_pPlayer->m_rgAmmo[m_iPrimaryAmmoType]-=n;m_fInReload=FALSE;}
        // ReGameDLL weapons.cpp ItemPostFrame's predicted attack gates.
        if((m_pPlayer->pev->button&IN_ATTACK2)&&m_flNextSecondaryAttack<=0&&!m_pPlayer->m_bIsDefusing)
        {SecondaryAttack();m_pPlayer->pev->button&=~IN_ATTACK2;}
        else if((m_pPlayer->pev->button&IN_ATTACK)&&m_flNextPrimaryAttack<=0)
            PrimaryAttack();
    }
    void FallInit(){}void SendWeaponAnim(int value,int){lastAnimation=value;}
    BOOL DefaultDeploy(char*,char*,int animation,const char* extension,int)
    {if(!deployReady)return FALSE;lastAnimation=animation;std::strcpy(m_pPlayer->m_szAnimExtention,extension);m_pPlayer->m_flNextAttack=.75f;m_flTimeWeaponIdle=1.5f;return TRUE;}
    BOOL DefaultReload(int capacity,int animation,float delay)
    {if(m_iClip>=capacity||m_pPlayer->m_rgAmmo[m_iPrimaryAmmoType]<=0)return FALSE;m_fInReload=TRUE;m_pPlayer->m_flNextAttack=delay;lastAnimation=animation;return TRUE;}
    void PlayEmptySound(){}void KickBack(float,float,float,float,float,float,int){}
};
inline bool FClassnameIs(entvars_t* vars,const char* name){return !std::strcmp(vars->classname,name);}
inline bool CSOL_WeaponsReady(){return ready;}
bool CSOL_IsWeapon(CBasePlayerWeapon*);
const ItemInfo* CSOL_ItemInfo(int);
void UTIL_PrecacheOtherWeapon(const char*);
inline void UTIL_Remove(CBaseEntity* entity){entity->removed=true;}
inline void SET_MODEL(edict_t*,const char*){}
inline void PRECACHE_MODEL(const char*){}inline void PRECACHE_SOUND(const char*){}inline void PRECACHE_GENERIC(const char*){}
inline void CVAR_REGISTER(cvar_t*){}inline int REG_USER_MSG(const char*,int){return 1;}
inline std::vector<std::byte> message;
inline int GETPLAYERUSERID(edict_t* e){return e->entity->entindex();}
inline void MESSAGE_BEGIN(int,int,const void*,entvars_t*){message.clear();}
inline void MESSAGE_BEGIN(int,int){message.clear();}inline void WRITE_BYTE(int b){message.push_back(std::byte(b));}
inline void WRITE_SHORT(int b){WRITE_BYTE(b&255);WRITE_BYTE((b>>8)&255);}
inline void MESSAGE_END(){csol::BeamEffect effect;if(csol::DecodeBeamEffect(message,effect))effects.push_back(effect);}
inline void UTIL_MakeVectors(const Vector&){gpGlobals->v_forward={1,0,0};gpGlobals->v_right={0,1,0};gpGlobals->v_up={0,0,1};}
inline int UTIL_PointContents(const Vector&){return 0;}
inline void UTIL_TraceLine(const Vector& source,const Vector& end,int,edict_t*,TraceResult* out)
{
    lastTraceStart=source;
    *out={};out->vecEndPos=end;out->flFraction=blocked?.5f:1.f;
    if(primaryImpactEnabled&&(end-source).Length()>1000)
    {out->vecEndPos=primaryImpactPoint;out->flFraction=.02f;return;}
    if(!blocked)for(auto* e:entities)if((e->pev->origin-end).Length()<.1f){out->pHit=e->edict();out->flFraction=.99f;break;}
}
inline CBaseEntity* UTIL_PlayerByIndex(int id){for(auto* e:entities)if(e->index==id)return e;return nullptr;}
inline CBaseEntity* UTIL_FindEntityInSphere(CBaseEntity* previous,const Vector& origin,float range)
{
    bool next=previous==nullptr;
    for(auto* e:entities){if(next&&(e->pev->origin-origin).Length()<=range)return e;if(e==previous)next=true;}return nullptr;
}
#define LINK_ENTITY_TO_CLASS(...)
