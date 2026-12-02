// SPDX-License-Identifier: GPL-3.0-or-later
#include "../runtime.hpp"
#include "balrog1_attachment.hpp"
#include <r_efx.h>
#include <event_api.h>
#include <algorithm>
#include <array>
#include <bit>
#include <climits>
#include <cmath>
#include <numbers>

#pragma clang fp contract(off)
namespace csol::client {
namespace {
constexpr char Sprite[]="sprites/flame_burn01.spr";
struct Owned {TEMPENTITY* temp{};int token{};};
std::array<Owned,512> owned;
model_t* sprite{};int nextToken{};std::uint64_t epoch{};
bool Owns(const Owned& slot);
void Retire(TEMPENTITY* temp)
{temp->die=-1;temp->flags=(temp->flags&~FTENT_FADEOUT)|FTENT_NOMODEL;}
void Follow(TEMPENTITY* temp,float,float)
{
 const auto generation=epoch;const int token=temp->entity.curstate.iuser4;
 const auto current=[&]{return generation==epoch&&temp->callback==Follow&&temp->entity.curstate.iuser4==token;};
 const auto* owner=engine.GetEntityByIndex?engine.GetEntityByIndex(temp->clientIndex):nullptr;
 if(!current())return;
 // CS does not transmit remote health. Its scenario pool retires a target
 // with solidNOT/NODRAW; use that lifecycle in place of CSO's health field.
 if(!owner||!owner->model||owner->curstate.solid==SOLID_NOT||
    (owner->curstate.effects&EF_NODRAW)||owner->curstate.spectator){Retire(temp);return;}
 if(owner->player)
 {
  const auto* local=engine.GetLocalPlayer?engine.GetLocalPlayer():nullptr;
  if(!current())return;
  // Original02A426F4 checks packet freshness for players. Its flags2=0
  // allocation does not take that optional branch for nonplayers.
  if(local&&owner->curstate.messagenum!=local->curstate.messagenum)
  {temp->flags|=FTENT_NOMODEL;return;}
 }
 temp->flags&=~FTENT_NOMODEL;
 const float x=temp->tentOffset[0],y=temp->tentOffset[1];
 // Client02A3FD0E..FD9F rounds radians and both trig results separately.
 const float radians=static_cast<float>(double(owner->angles[1]/180.f)*std::numbers::pi);
 const float cosine=static_cast<float>(std::cos(double(radians)));
 const float sine=static_cast<float>(std::sin(double(radians)));
 temp->entity.origin[0]=(x*cosine-y*sine)+owner->origin[0];
 temp->entity.origin[1]=(x*sine+y*cosine)+owner->origin[1];
 temp->entity.origin[2]=owner->origin[2]+temp->tentOffset[2];
}
bool Owns(const Owned& slot)
{return slot.temp&&slot.temp->callback==Follow&&slot.temp->entity.curstate.iuser4==slot.token;}
auto Available(double now)
{return std::find_if(owned.begin(),owned.end(),[&](const Owned& slot){return !Owns(slot)||now>double(slot.temp->die)+1.;});}
bool Resolve(std::uint64_t generation)
{
 if(sprite)return true;
 if(!engine.pEventAPI||!engine.pEventAPI->EV_FindModelIndex||!engine.hudGetModelByIndex)return false;
 const int index=engine.pEventAPI->EV_FindModelIndex(Sprite);if(generation!=epoch||index<=0)return false;
 auto* found=engine.hudGetModelByIndex(index);if(generation!=epoch)return false;
 if(!found||found->type!=mod_sprite||found->numframes<=0)return false;
 sprite=found;return true;
}
}
void PrepareBalrog1Attachments(){Resolve(epoch);}
void ResetBalrog1Attachments()
{
 ++epoch;sprite=nullptr;
 for(auto& slot:owned){if(Owns(slot))Retire(slot.temp);slot={};}
}
bool ConsumeBalrog1Attachment(int size,const void* data)
{
 if(!data||size<5)return false;
 const auto* b=static_cast<const unsigned char*>(data);
 if(b[0]!=42||(unsigned(b[3])|(unsigned(b[4])<<8))!=34)return false;
 if(size!=15)return true;
 const auto word=[&](unsigned at){return std::bit_cast<std::int16_t>(std::uint16_t(b[at]|unsigned(b[at+1])<<8));};
 const int ownerIndex=word(1);const float duration=static_cast<float>(double(word(11))*.1);
 if(ownerIndex<=0||!std::isfinite(duration)||duration<0||!engine.GetClientTime||!engine.GetEntityByIndex||
    !engine.pEfxAPI||!engine.pEfxAPI->CL_TempEntAllocHigh)return true;
 const auto generation=epoch;
 if(!Resolve(generation))return true;
 const auto* owner=engine.GetEntityByIndex(ownerIndex);if(generation!=epoch||!owner||!owner->model)return true;
 const double now=engine.GetClientTime();if(generation!=epoch||!std::isfinite(now)||!std::isfinite(now+duration))return true;
 if(Available(now)==owned.end())return true;
 float position[3];for(unsigned i=0;i<3;++i)position[i]=owner->origin[i]+float(word(5+2*i))*.125f;
 auto* temp=engine.pEfxAPI->CL_TempEntAllocHigh(position,sprite);
 if(!temp)return true;
 if(generation!=epoch){if(!temp->callback&&!temp->entity.curstate.iuser4){temp->die=-1;temp->flags|=FTENT_NOMODEL;}return true;}
 if(temp->callback||temp->entity.curstate.iuser4)return true;
 const auto slot=Available(now);if(slot==owned.end()){temp->die=-1;temp->flags|=FTENT_NOMODEL;return true;}
 nextToken=nextToken==INT_MAX?1:nextToken+1;*slot={temp,nextToken};
 temp->entity.curstate.iuser4=nextToken;temp->entity.curstate.iuser3=word(13);
 temp->flags=FTENT_PERSIST|FTENT_FADEOUT|FTENT_SPRANIMATE|FTENT_SPRANIMATELOOP|FTENT_CLIENTCUSTOM;
 temp->callback=Follow;temp->clientIndex=short(ownerIndex);
 for(unsigned i=0;i<3;++i)temp->tentOffset[i]=float(word(5+2*i))*.125f;
 temp->die=static_cast<float>(now+duration);temp->fadeSpeed=1;temp->frameMax=float(sprite->numframes);
 temp->entity.curstate.frame=0;temp->entity.curstate.framerate=10;
 temp->entity.curstate.rendermode=kRenderTransAdd;temp->entity.curstate.renderfx=14;
 temp->entity.curstate.renderamt=temp->entity.baseline.renderamt=254;temp->entity.curstate.scale=.3f;
 return true;
}
}
