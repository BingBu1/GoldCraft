// SPDX-License-Identifier: GPL-3.0-or-later
// Actual shared installer; sibling callbacks are controlled forwarding adapters.
#include "../../native/csol/client/user_message_chain.hpp"
#include <iostream>
#include <map>
#include <source_location>
#include <string_view>

#ifdef CSOL_MESSAGE_CHAIN_LEGACY
// The pre-fix installer has no native-initialization observer. Keep the same
// callback/reinitialization sequence when compiling its negative control.
namespace csol::client
{
inline std::array<int, 0> CaptureChainedUserMessageHeads() { return {}; }
inline void RefreshChainedUserMessageHeads(const std::array<int, 0>&) {}
}
#endif

namespace fixture
{
constexpr std::array names{"ResetHUD","InitHUD","MPToCL","ZBSVer2","HideWeapon","StatusIcon"};
constexpr unsigned reset=1,init=2,mp=4,zbs=8,hide=16,status=32;
// plugin.cpp initialization order, including Display called by CharacterEffects.
constexpr std::array masks{reset|hide, reset|init|hide, init, mp|zbs|init|reset|hide,
    mp|init|reset|hide, mp|reset|init, init|reset, init|reset, zbs|init|reset|hide,
    zbs|init|reset|hide, mp|init|reset|hide, mp|init|reset|hide};
// The skill panel consumes native ZBSVer2/16/17. Ordinary StatusIcon remains
// stock-owned and must not acquire a second layout or visibility consumer.
std::array<std::array<pfnUserMsgHook,names.size()>,masks.size()> previous{};
std::map<std::string,pfnUserMsgHook> heads;
std::vector<int> called;
int checks{},terminalCalls{},depth{};
std::array<pfnUserMsgHook,names.size()> foreignPrevious{};
int foreignCalls{};
bool nativePresent=true;
void Check(bool value, std::source_location at=std::source_location::current())
{ ++checks;if(!value)throw std::runtime_error("message chain line "+std::to_string(at.line())); }
int Native(const char*,int,void*) { ++terminalCalls;return 73; }
int Foreign(const char* name,int size,void* data)
{
    ++foreignCalls;
    const auto slot=std::find_if(names.begin(),names.end(),[name](const char* value){return std::string_view(value)==name;});
    Check(slot!=names.end());
    return foreignPrevious[slot-names.begin()](name,size,data);
}
template<std::size_t Module,std::size_t Message>
int Callback(const char* name,int size,void* data)
{
    Check(++depth<=int(masks.size()));
    called.push_back(int(Module));
    const int result=previous[Module][Message] ? previous[Module][Message](name,size,data) : 1;
    --depth;return result;
}
template<std::size_t Module,std::size_t... Message>
constexpr auto Callbacks(std::index_sequence<Message...>)
{return std::array<pfnUserMsgHook,names.size()>{Callback<Module,Message>...};}
template<std::size_t... Module>
constexpr auto Modules(std::index_sequence<Module...>)
{return std::array{Callbacks<Module>(std::make_index_sequence<names.size()>{})...};}
constexpr auto callbacks=Modules(std::make_index_sequence<masks.size()>{});
void Install(std::size_t module)
{
    for(std::size_t message=0;message<names.size();++message)
        if(masks[module]&(1u<<message))
            csol::client::InstallChainedUserMessage(names[message],callbacks[module][message],previous[module][message]);
}
void Verify()
{
    for(std::size_t message=0;message<names.size();++message)
    {
        std::vector<int> expected;
        for(std::size_t i=masks.size();i>0;--i)if(masks[i-1]&(1u<<message))expected.push_back(int(i-1));
        called.clear();const int before=terminalCalls;
        if(expected.empty()&&!nativePresent)
        {
            // A stock-only message stays absent after the native table is
            // removed. CSOL must not register an unused StatusIcon consumer.
            Check(!heads.contains(names[message]));
            Check(terminalCalls==before&&depth==0);
            continue;
        }
        Check(heads.at(names[message])(names[message],0,nullptr)==(nativePresent?73:1));
        Check(called==expected && terminalCalls==before+int(nativePresent) && depth==0);
    }
}
}
namespace csol::client { metahook_api_t* api{};cl_enginefunc_t engine{}; }
int main()
{
    using namespace fixture;
    try
    {
        static metahook_api_t host;csol::client::api=&host;
        host.HookUserMsg=[](const char* name,pfnUserMsgHook callback)->pfnUserMsgHook
        {auto found=heads.find(name);if(found==heads.end())return nullptr;auto old=found->second;found->second=callback;return old;};
        csol::client::engine.pfnHookUserMsg=[](const char* name,pfnUserMsgHook callback)->int{heads[name]=callback;return 1;};
        host.FindUserMsgHook=[](const char* name)->usermsg_t*
        {
            const auto found=heads.find(name);if(found==heads.end())return nullptr;
            static usermsg_t message;message.function=found->second;return &message;
        };
        for(const char* name:names)heads[name]=Native;
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();
        for(std::size_t i=0;i<masks.size();++i){Install(i);Verify();}
        for(std::size_t i=masks.size();i>0;--i){Install(i-1);Verify();}
        // GoldCraft's outer HUD_Init wraps ResetHUD after CSOL returns. An
        // unknown DLL callback must stay intact during repeated module init.
        for(std::size_t i=0;i<names.size();++i){foreignPrevious[i]=heads[names[i]];heads[names[i]]=Foreign;}
        const int beforeForeign=foreignCalls;
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();Check(foreignCalls==beforeForeign+int(names.size()));
        for(const char* name:names)Check(heads[name]==Foreign);
        // A no-op downstream initialization must not create another link.
        auto before=csol::client::CaptureChainedUserMessageHeads();
        csol::client::RefreshChainedUserMessageHeads(before);
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();
        for(const char* name:names)Check(heads[name]==Foreign);
        // Actual stock HUD_Init re-registers stock messages, but has no
        // MPToCL/ZBSVer2 registrations. Preserve those outer extension chains.
        before=csol::client::CaptureChainedUserMessageHeads();
        for(std::size_t i=0;i<names.size();++i)if((1u<<i)&(reset|init|hide|status))heads[names[i]]=Native;
        csol::client::RefreshChainedUserMessageHeads(before);
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();Check(heads["MPToCL"]==Foreign && heads["ZBSVer2"]==Foreign);
        // A complete native table replacement still reinstalls every module.
        before=csol::client::CaptureChainedUserMessageHeads();
        for(const char* name:names)heads[name]=Native;
        csol::client::RefreshChainedUserMessageHeads(before);
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();
        // Removed entries are registered through the engine fallback; no
        // stale previous callback survives removal of the original terminal.
        before=csol::client::CaptureChainedUserMessageHeads();heads.clear();nativePresent=false;
        csol::client::RefreshChainedUserMessageHeads(before);
        for(std::size_t i=0;i<masks.size();++i)Install(i);
        Verify();
        std::cout<<"message chain checks="<<checks<<" errors=0\n";
        return 0;
    }
    catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}
}
