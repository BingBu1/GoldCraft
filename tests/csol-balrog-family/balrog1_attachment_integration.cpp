// SPDX-License-Identifier: GPL-3.0-or-later
#define main AttachmentUnitMain
#include "balrog1_attachment_sdk.cpp"
#undef main
#include "../../native/csol/client/scenario/core/scenario_effects.hpp"
#include "../../native/csol/client/resource_refresh.hpp"
#include <map>

namespace integration {
std::map<std::string,pfnUserMsgHook> hooks;
unsigned previousCalls{},syncs{};
int Previous(const char*,int,void*){++previousCalls;return 73;}
}
namespace csol::client {
metahook_api_t host{};metahook_api_t* api=&host;ref_params_t view{};
void SynchronizeSession(){++integration::syncs;}
void InitializeFrozenDeath(){}void ResetFrozenDeath(){}
bool ConsumeFrozenSmoke(int,const void*){return false;}
void ResetFrozenSmoke(){}void FrozenSmokeFrame(){}
bool ConsumeOberonHint(int,const void*){return false;}void ResetOberonHints(){}
bool ConsumeWallUpgradeHint(int,const void*){return false;}void ResetWallUpgradeHints(){}
bool ConsumeWallUpgradeHud(int,const void*){return false;}
bool ConsumeMonsterStains(int,const void*){return false;}
bool ConsumeMonsterImpact(int,const void*){return false;}
bool ConsumeCsoTent(int,const void*){return false;}
}
int main()
{
 using namespace attachment_fixture;using namespace csol::client;
 try
 {
  Setup();
  host.HookUserMsg=[](const char* name,pfnUserMsgHook callback)->pfnUserMsgHook{
   auto& value=integration::hooks[name];const auto old=value?value:integration::Previous;value=callback;return old;
  };
  engine.pfnHookUserMsg=[](const char* name,pfnUserMsgHook callback){integration::hooks[name]=callback;return 1;};
  InitializeScenarioEffects();Check(finds==1&&models==1,"actual initialization prepares cached attachment resource");
  const auto send=[](const char* name,int size,void* data){return integration::hooks.at(name)(name,size,data);};
  auto packet=Packet();Check(send("MPToCL",15,packet.data())==1&&allocations==1,"actual MPToCL dispatcher reaches attachment consumer");
  Check(integration::syncs==1&&!integration::previousCalls,"session synchronizes before consuming recognized effect");
  auto unknown=packet;unknown[3]=78;Check(send("MPToCL",15,unknown.data())==73&&integration::previousCalls==1,"another effect34 resource retains downstream message dispatch");
  Check(send("MPToCL",14,packet.data())==1&&allocations==1,"actual chain rejects truncated recognized attachment");
  Check(send("InitHUD",0,nullptr)==73&&temps[0].die==-1,"actual InitHUD chain clears owned attachment before native handler");
  send("MPToCL",15,packet.data());Check(allocations==2,"attachment can resolve and allocate in next scene generation");
  InvalidateScenarioEffectResources();Check(temps[1].die==-1&&(temps[1].flags&FTENT_NOMODEL),"actual resource transaction retires cached attachment ownership");
  send("MPToCL",15,packet.data());Check(allocations==3&&finds==3&&models==3,"resource invalidation re-resolves model before accepting new effect");
  ShutdownScenarioEffects();Check(temps[2].die==-1,"actual shutdown clears final attachment");
 }
 catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}
 std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";return failures?1:0;
}
