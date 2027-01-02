// SPDX-License-Identifier: GPL-3.0-or-later
// Actual server adapter methods; engine identities, callbacks and transport
// are controlled. No actual clients, network channel or GameRules is claimed.
#include "../../native/csol/scenario/core/map_vote.hpp"
#include "../../native/csol/scenario/core/classic_survival.hpp"
#include <algorithm>
#include <bitset>
#include <charconv>
#include <climits>
#include <cmath>
#include <cstring>
#include <functional>
#include <iostream>
#include <string>
#include <vector>
using namespace csol::scenario::map_vote;
using csol::scenario::IsLegacyDifficultyVoteId;
using csol::scenario::LegacyDifficultyMaps;
unsigned checks{},failures{},transportViolations{};
void Check(bool ok,const char* label){++checks;if(!ok){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
constexpr int FL_CLIENT=1,FL_FAKECLIENT=2,FL_PROXY=4,FL_KILLME=8,MSG_ONE=1;
struct edict_t;
struct CBaseEntity {virtual ~CBaseEntity()=default;static CBaseEntity* Instance(edict_t*);};
struct CBasePlayer:CBaseEntity {bool has_disconnected{};};
struct edict_t {bool free{};struct {int flags{};}v;int userid{},slot{};CBaseEntity* object{};};
CBaseEntity* CBaseEntity::Instance(edict_t* e){return e->object;}
std::array<edict_t,33> entities;
std::array<CBasePlayer,33> players;
struct Globals {float time{};} globals,*gpGlobals=&globals;
struct Engine {bool pfnGetPlayerUserId{true},pfnMessageBegin{true},pfnMessageEnd{true},pfnWriteByte{true},pfnRandomLong{true};}g_engfuncs;
std::vector<std::string> arguments;
std::uint32_t tieValue{};
struct Packet {int recipient{},id{};std::vector<std::byte> bytes;};
std::vector<Packet> packets;
bool packetOpen{};
std::function<void()> beginHook;
void Begin(int type,int id,const void*,edict_t* entity)
{
    if(type!=MSG_ONE||packetOpen)++transportViolations;packetOpen=true;
    packets.push_back({entity->slot,id,{}});if(beginHook){auto hook=std::move(beginHook);hook();}
}
void Write(int value){if(!packetOpen)++transportViolations;packets.back().bytes.push_back(std::byte(value));}
void End(){if(!packetOpen)++transportViolations;packetOpen=false;}
#define GETPLAYERUSERID(e) ((e)->userid)
#define INDEXENT(i) (&entities.at(i))
#define ENTINDEX(e) ((e)->slot)
#define RANDOM_LONG(a,b) (tieValue)
#define MESSAGE_BEGIN(t,id,p,e) Begin(t,id,p,e)
#define WRITE_BYTE(v) Write(v)
#define MESSAGE_END() End()
#define CMD_ARGC() int(arguments.size())
#define CMD_ARGV(i) arguments.at(i).c_str()
Vote vote;
std::uint32_t generation{1};
std::uint64_t epoch{1};
int message{100};
bool busy{},sending{};
std::bitset<MaxChoices> availableCards;
struct Recipient {std::uint32_t token{},revision{};std::uint16_t seconds{};double sentAt{-1};VoteCatalog catalog{};};
std::array<Recipient,MaxPlayers> recipients{};
#include "actual_server.inc"

const std::array choices{Choice{74,"zs_lostcity"},Choice{77,"zs_lastclue"},Choice{98,"zs_deadend"}};
void Reset(unsigned humans=1,std::span<const Choice> slate=choices)
{
    CSOL_ResetScenarioMapVote();message=100;globals.time=0;packets.clear();beginHook={};packetOpen=false;busy=sending=false;
    arguments={};tieValue=0;
    for(unsigned i=1;i<=32;++i){entities[i]={false,{i<=humans?FL_CLIENT:0},int(100+i),int(i),&players[i]};players[i].has_disconnected=false;}
    Check(vote.Begin(++generation,slate,"zs_trap",0,10),"test slate starts without changing production map allowlist");
}
Snapshot Last(unsigned slot)
{
    Snapshot value;
    for(auto it=packets.rbegin();it!=packets.rend();++it)if(it->recipient==int(slot)){
        Check(Decode(it->bytes,value),"actual sent packet decodes");return value;
    }
    Check(false,"expected recipient packet exists");return {};
}
void Command(unsigned slot,unsigned id,std::uint32_t nonce=0)
{
    arguments={CommandName,std::to_string(nonce?nonce:generation),std::to_string(id)};
    Check(CSOL_ScenarioMapVoteCommand(&entities[slot],CommandName),"registered command consumed");
}
void Network()
{
    Reset(32);Check(!CSOL_UpdateScenarioMapVote(),"initial send does not prematurely settle");
    Check(packets.size()==32&&Last(1).eligible==32,"actual traversal sends one snapshot to32 humans");
    const auto initial=packets.size();for(unsigned i=0;i<100;++i){Command(1,74);CSOL_UpdateScenarioMapVote();}
    Check(packets.size()==initial,"submission flood cannot bypass snapshot throttle");
    globals.time=.25f;CSOL_UpdateScenarioMapVote();
    Check(packets.size()==initial+32&&Last(1).selection==74&&Last(2).selection==0,"per-recipient selection and aggregate broadcast");
    auto snapshot=Last(1);Check(snapshot.choices[0].votes==1,"one connection receives one ballot under command flood");
    Command(1,77);globals.time=.5f;CSOL_UpdateScenarioMapVote();snapshot=Last(1);
    Check(snapshot.choices[0].votes==0&&snapshot.choices[1].votes==1,"actual command revote moves one count");
    Command(1,98,generation-1);globals.time=.75f;CSOL_UpdateScenarioMapVote();Check(Last(1).selection==77,"stale generation cannot change selection");
    entities[1].userid=999;globals.time=1;CSOL_UpdateScenarioMapVote();snapshot=Last(1);
    Check(snapshot.selection==0&&snapshot.choices[1].votes==0,"slot reuse revokes old ballot before next send");
    entities[2].v.flags=FL_CLIENT|FL_FAKECLIENT;entities[3].v.flags=FL_CLIENT|FL_PROXY;players[4].has_disconnected=true;
    globals.time=1.25f;CSOL_UpdateScenarioMapVote();Check(Last(1).eligible==29,"bots proxies and disconnected players cannot vote");
}
void Completion()
{
    Reset(2);CSOL_UpdateScenarioMapVote();Command(1,74);Command(2,77);
    globals.time=9.99f;Check(!CSOL_UpdateScenarioMapVote(),"deadline not shortened by complete electorate");
    tieValue=1;globals.time=10;const auto winner=CSOL_UpdateScenarioMapVote();
    Check(winner&&winner->id==77,"actual server finish selects tied winner from engine random value");
    Check(Last(1).phase==Phase::Finished&&Last(1).winner==77&&Last(1).seconds==0,"terminal packet is sent before returning winner");
    Check(!CSOL_UpdateScenarioMapVote(),"winner delivered to owning rules only once");
    Reset(2);CSOL_UpdateScenarioMapVote();Command(1,74);globals.time=.1f;CSOL_CancelScenarioMapVote();
    const auto before=packets.size();Check(!CSOL_UpdateScenarioMapVote(),"admin cancellation cannot produce destination");
    Check(packets.size()==before+2&&Last(1).phase==Phase::Cancelled&&Last(1).seconds==0,"cancel bypasses throttle and sends immediate terminal state");
    Reset(2);CSOL_UpdateScenarioMapVote();globals.time=10;
    beginHook=[](){CSOL_ResetScenarioMapVote();};
    const auto size=packets.size();Check(!CSOL_UpdateScenarioMapVote(),"map reset during terminal send revokes winner dispatch");
    Check(packets.size()==size+1&&!packetOpen&&vote.State()==Phase::Idle,"reset completes current packet without sending stale next recipient");
}
void InvalidCommands()
{
    Reset();CSOL_UpdateScenarioMapVote();const auto revision=vote.Revision();
    for(const auto& pair:std::array{std::pair{"-1","74"},std::pair{"1x","74"},std::pair{"999999999999","74"},std::pair{"1","65536"}}){
        arguments={CommandName,pair.first,pair.second};CSOL_ScenarioMapVoteCommand(&entities[1],CommandName);
        Check(vote.Revision()==revision,"malformed arguments cannot mutate vote");
    }
    Check(!CSOL_ScenarioMapVoteCommand(&entities[1],"buy"),"unrelated command retains native dispatcher");
    busy=true;Command(1,74);busy=false;Check(vote.Revision()==revision,"nested command rejected while sender owns state");
}
void MixedClients()
{
    const auto& map=LegacyDifficultyMaps[1];
    const std::array slate{choices[0],choices[1],Choice{map.voteId,map.tableName}};
    Reset(3,slate);
    CSOL_UpdateScenarioMapVote();
    Check(Last(1).count==2&&Last(2).count==2,"legacy clients begin with a usable slate");
    const auto negotiate=[&](unsigned slot,std::uint32_t nonce) {
        arguments={ExpandedVoteCommand,std::to_string(nonce)};
        Check(CSOL_ScenarioMapVoteCommand(&entities[slot],ExpandedVoteCommand),"v2 command consumed");
    };
    negotiate(2,generation-1);Command(2,map.voteId);
    globals.time=.25f;CSOL_UpdateScenarioMapVote();
    Check(Last(2).count==2&&Last(2).selection==0,"stale negotiation and hidden choice cannot cast");
    negotiate(2,generation);CSOL_UpdateScenarioMapVote();
    const auto expanded=Last(2);
    Check(expanded.count==3&&expanded.choices[2].id==map.voteId,"current connection immediately receives expanded slate");
    Command(1,74);Command(2,map.voteId);negotiate(3,generation);Command(3,map.voteId);
    globals.time=.5f;CSOL_UpdateScenarioMapVote();
    const auto legacy=Last(1), current=Last(2);
    Check(legacy.count==2&&legacy.selection==74&&legacy.choices[0].votes==1&&legacy.eligible==3,
          "legacy vote appears in the shared tally");
    Check(current.count==3&&current.selection==map.voteId&&current.choices[0].votes==1&&current.choices[2].votes==2,
          "new and old clients vote in one election");
    globals.time=10;const auto winner=CSOL_UpdateScenarioMapVote();
    Check(winner&&winner->id==map.voteId&&winner->mapName==map.tableName,"winning variant retains distinct ruleset identity");
    Check(Last(1).phase==Phase::Cancelled&&!Last(1).winner&&Last(1).count==2,
          "legacy client closes without an unsupported winner");
    Check(Last(2).phase==Phase::Finished&&Last(2).winner==map.voteId,"new client sees the actual winner");

    Reset(2,slate);CSOL_UpdateScenarioMapVote();negotiate(2,generation);Command(2,map.voteId);
    ++entities[2].userid;Command(2,map.voteId);
    globals.time=.25f;CSOL_UpdateScenarioMapVote();
    Check(Last(2).count==2&&Last(2).selection==0,"reused slot loses negotiation and previous ballot");
    negotiate(2,generation);CSOL_UpdateScenarioMapVote();
    Check(Last(2).count==3&&Last(2).choices[2].votes==0,"old identity cannot donate a vote to the new connection");
}
void EventClients()
{
    const std::array slate{choices[0],Choice{16079,"zs_lostcity_hard"},
                           Choice{60101,"zs_nightmare_event"},Choice{60102,"zs_nightmare_lightzombie"}};
    Reset(4,slate);CSOL_UpdateScenarioMapVote();
    const auto negotiate=[&](unsigned slot,const char* command,std::uint32_t nonce) {
        arguments={command,std::to_string(nonce)};
        Check(CSOL_ScenarioMapVoteCommand(&entities[slot],command),"version negotiation consumed");
    };
    negotiate(2,ExpandedVoteCommand,generation);
    negotiate(3,EventVoteCommand,generation-1);
    negotiate(4,EventVoteCommand,generation);
    Command(1,60101);Command(2,60102);Command(3,60101);Command(4,60102);
    globals.time=.25f;CSOL_UpdateScenarioMapVote();
    Check(Last(1).count==1 && Last(2).count==2 && !Last(2).selection && !Last(3).selection,
          "base, expanded and stale handshakes cannot select hidden maps");
    Check(Last(4).count==4 && Last(4).selection==60102 && Last(4).choices[2].votes==0 &&
          Last(4).choices[3].votes==1,"event client can vote for unsigned high ID");
    negotiate(3,EventVoteCommand,generation);
    negotiate(4,ExpandedVoteCommand,generation);
    Command(3,60101);Command(4,60101);Command(2,16079);
    globals.time=10;const auto winner=CSOL_UpdateScenarioMapVote();
    Check(winner && winner->id==60101 && winner->mapName=="zs_nightmare_event" &&
          Last(1).phase==Phase::Cancelled && Last(2).phase==Phase::Cancelled &&
          Last(3).winner==60101 && Last(4).winner==60101,
          "event winner is authoritative with older catalogs closed");
}
void ChallengeClients()
{
    const std::array slate{choices[0],Choice{60102,"zs_nightmare_lightzombie"},
                           Choice{60208,"zs_deadend_max"},Choice{117,"zs_angra"}};
    Reset(4,slate);CSOL_UpdateScenarioMapVote();
    auto negotiate=[](unsigned slot,const char* command,std::uint32_t nonce) {
        arguments={command,std::to_string(nonce)};
        Check(CSOL_ScenarioMapVoteCommand(&entities[slot],command),"catalog handshake consumed");
    };
    negotiate(1,EventVoteCommand,generation);
    negotiate(2,ChallengeVoteCommand,generation-1);
    negotiate(3,ChallengeVoteCommand,generation);
    negotiate(4,ChallengeVoteCommand,generation);
    Command(1,117);Command(2,60208);Command(3,60208);Command(4,117);
    globals.time=.25f;CSOL_UpdateScenarioMapVote();
    Check(Last(1).count==2 && Last(2).count==1 && !Last(1).selection && !Last(2).selection,
          "v3 and stale v4 requests cannot vote on hidden maps");
    Check(Last(3).selection==60208 && Last(4).selection==117 && Last(4).count==4 &&
          Last(4).choices[2].votes==1 && Last(4).choices[3].votes==1,"v4 sees the two new kinds of ticket");
    Command(3,117);
    globals.time=10;const auto winner=CSOL_UpdateScenarioMapVote();
    Check(winner && winner->id==117 && Last(1).phase==Phase::Cancelled && Last(3).winner==117,
          "only v4 sees an Angra winner");
}
void FinaleClients()
{
    const std::array slate{choices[0],Choice{117,"zs_angra"},Choice{60209,"zs_trapgate"}};
    Reset(4,slate);CSOL_UpdateScenarioMapVote();
    for (unsigned slot=1;slot<=4;++slot) {
        const char* command=slot==1?ChallengeVoteCommand:FinaleVoteCommand;
        arguments={command,std::to_string(generation-(slot==2))};
        Check(CSOL_ScenarioMapVoteCommand(&entities[slot],command),"finale negotiation consumed");
        Command(slot,60209);
    }
    globals.time=.25f;CSOL_UpdateScenarioMapVote();
    Check(Last(1).count==2 && Last(2).count==1 && !Last(1).selection && !Last(2).selection &&
          Last(3).count==3 && Last(4).selection==60209 && Last(3).choices[2].votes==2,
          "only two current v5 recipients can select the finale");
    globals.time=10;const auto winner=CSOL_UpdateScenarioMapVote();
    Check(winner && winner->id==60209 && winner->mapName=="zs_trapgate" &&
          Last(1).phase==Phase::Cancelled && Last(2).phase==Phase::Cancelled &&
          Last(3).winner==60209 && Last(4).winner==60209,"v4 does not display a false winner");
}
int main(){FinaleClients();Network();Completion();InvalidCommands();MixedClients();EventClients();ChallengeClients();Check(transportViolations==0,"all32 recipients and callback reset preserve message boundaries");std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;}
