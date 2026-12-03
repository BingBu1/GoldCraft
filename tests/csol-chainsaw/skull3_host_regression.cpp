// SPDX-License-Identifier: GPL-3.0-or-later
// Keep original SKULL-3 checks; use the current shared host and real new type.
#include "../csol-scenario-rules-session/sdk_engine.hpp"
#include "../../native/csol/server/weapons/wpn_chainsaw.cpp"
namespace sdk_test {
// The original runner starts one process per group. Preserve its registered
// CVAR storage when exercising several unchanged groups in one SDK process.
struct ChainsawRegressionEngine final:Engine {
 inline static std::map<std::string,std::pair<cvar_t*,std::string>> registrations;
 ChainsawRegressionEngine(){for(const auto& [name,value]:registrations){
  Var(name.c_str()).registered=value.first;Set(name.c_str(),value.second.c_str());}}
 ~ChainsawRegressionEngine(){Clear();for(const auto& [name,value]:cvars)
  if(value.registered)registrations[name]={value.registered,value.text};}
};
}
#define Engine ChainsawRegressionEngine
#define main OriginalSkull3Main
#include "../csol-skull3/pair_sdk.cpp"
#undef main
#undef Engine
int main(int argc,char** argv)
{
    for(const int group:{0,13,14,40,41,42,43,44,45,46,47,48,49,50,51,52,53,60,61}){
        auto token=std::to_string(group);char* args[]{argv[0],token.data()};
        const int result=OriginalSkull3Main(2,args);if(result)return result;
    }
    std::cout<<"{\"checks\":"<<assertions<<",\"failures\":"<<failed<<",\"groups\":19}\n";
    return failed?1:0;
}
