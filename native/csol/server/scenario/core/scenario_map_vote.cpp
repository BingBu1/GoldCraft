// SPDX-License-Identifier: GPL-3.0-or-later
#include "precompiled.h"
#include "../../../scenario/core/classic_maps.hpp"
#include "scenario_map_vote.h"
#include "scenario_gameplay.h"
#include "../../../scenario/core/map_catalog.hpp"
#include "../../../scenario/core/classic_survival.hpp"
#include "../../../scenario/core/map_vote_presentation.hpp"
#include <algorithm>
#include <bitset>
#include <charconv>
#include <cmath>
#include <cstring>
#include <memory>
#include <iterator>
#include <stdexcept>

namespace {
using namespace csol::scenario;
using namespace csol::scenario::map_vote;
Vote vote;
// Neither token is reset by map activation, so delayed commands cannot become
// valid again after a map change or same-map challenge replay.
std::uint32_t generation{};
std::uint64_t epoch{1};
int message{};
bool busy{},sending{};
std::bitset<MaxChoices> availableCards;
struct Recipient { std::uint32_t token{},revision{};std::uint16_t seconds{};double sentAt{-1};VoteCatalog catalog{}; };
std::array<Recipient,MaxPlayers> recipients{};
// Candidates also require a matching presentation card, BSP and scenario tables.
constexpr std::array<std::pair<std::uint16_t,const char*>,MaxChoices> voteMaps{{
    {74,"zs_lostcity"},{75,"zs_2gate"},{76,"zs_trap"},{77,"zs_lastclue"},
    {85,"zs_chaos"},{98,"zs_deadend"},{101,"zs_nightmare"},{106,"zs_trace"},{113,"zs_decoy"},
    // Season 5 chapter 1; chapters 2/3 follow through trigger_nextmap.
    {146,"zs_evacuate1"},{255,"at_attack"},
    {ClassicSurvivalMaps[0].voteId, ClassicSurvivalMaps[0].tableName},
    {ClassicSurvivalMaps[1].voteId, ClassicSurvivalMaps[1].tableName},
    {ClassicSurvivalMaps[2].voteId, ClassicSurvivalMaps[2].tableName},
    {LegacyDifficultyMaps[0].voteId, LegacyDifficultyMaps[0].tableName},
    {LegacyDifficultyMaps[1].voteId, LegacyDifficultyMaps[1].tableName},
    {LegacyDifficultyMaps[2].voteId, LegacyDifficultyMaps[2].tableName},
    {LegacyDifficultyMaps[3].voteId, LegacyDifficultyMaps[3].tableName},
    {HostEventMaps[0].id, HostEventMaps[0].fileName},
    {HostEventMaps[1].id, HostEventMaps[1].fileName},
    {ChallengeMaps[0].voteId, ChallengeMaps[0].tableName},
    {ChallengeMaps[1].voteId, ChallengeMaps[1].tableName},
    {ChallengeMaps[2].voteId, ChallengeMaps[2].tableName},
    {ChallengeMaps[3].voteId, ChallengeMaps[3].tableName},
    {ChallengeMaps[4].voteId, ChallengeMaps[4].tableName},
    {ChallengeMaps[5].voteId, ChallengeMaps[5].tableName},
    {ChallengeMaps[6].voteId, ChallengeMaps[6].tableName},
    {ChallengeMaps[7].voteId, ChallengeMaps[7].tableName},
    {117, "zs_angra"}, {TrapgateTicket, "zs_trapgate"}}};
static_assert(voteMaps.size() <= MaxChoices);

std::uint32_t Identity(edict_t* entity)
{
    if (!entity || entity->free || !g_engfuncs.pfnGetPlayerUserId ||
        !(entity->v.flags&FL_CLIENT) || (entity->v.flags&(FL_FAKECLIENT|FL_PROXY|FL_KILLME))) return 0;
    auto* player=dynamic_cast<CBasePlayer*>(CBaseEntity::Instance(entity));
    if (!player || player->has_disconnected) return 0;
    const auto id=GETPLAYERUSERID(entity);
    return id>0 ? std::uint32_t(id) : 0;
}
template<class T> bool Number(const char* text,T& value)
{
    if (!text || !*text) return false;
    const auto length=std::strlen(text);
    if (length>10) return false;
    const auto [end,error]=std::from_chars(text,text+length,value);
    return error==std::errc{} && end==text+length && value!=0;
}
bool Send(edict_t* entity,const Snapshot& snapshot)
{
    if (sending || message<64 || message>255 || !entity || entity->free ||
        !g_engfuncs.pfnMessageBegin || !g_engfuncs.pfnMessageEnd || !g_engfuncs.pfnWriteByte) return false;
    const auto bytes=Encode(snapshot);
    if (bytes.empty()) return false;
    // The complete packet is copied before callbacks. A hook may reset the
    // map's vote during Begin; still complete exactly this packet's End.
    sending=true;
    MESSAGE_BEGIN(MSG_ONE,message,nullptr,entity);
    for (const auto byte:bytes) WRITE_BYTE(std::to_integer<unsigned char>(byte));
    MESSAGE_END();
    sending=false;
    return true;
}
}

bool CSOL_PrecacheScenarioMapVote()
{
    if(busy||!g_engfuncs.pfnLoadFileForMe||!g_engfuncs.pfnFreeFile||!g_engfuncs.pfnPrecacheGeneric||!g_engfuncs.pfnRegUserMsg)return false;
    const auto startEpoch=epoch;
    struct Guard { Guard(){busy=true;}~Guard(){busy=false;} }guard;
    availableCards.reset();
    const auto release=g_engfuncs.pfnFreeFile;
    const auto read = [&](const char* path) -> Presentation {
        int length{};
        std::unique_ptr<unsigned char,decltype(release)> bytes(
            g_engfuncs.pfnLoadFileForMe(path,&length),release);
        if(epoch!=startEpoch||!bytes||length<=0||length>1024*1024)
            throw std::runtime_error("unavailable map-vote catalog");
        return ParsePresentation({reinterpret_cast<const char*>(bytes.get()),std::size_t(length)});
    };
    const auto complete = [&](const std::vector<std::string>& files) {
        for(const auto& path:files){
            int size{};std::unique_ptr<unsigned char,decltype(release)> item(
                g_engfuncs.pfnLoadFileForMe(path.c_str(),&size),release);
            if(epoch!=startEpoch||!item||size<=0)return false;
        }
        return epoch==startEpoch;
    };
    std::bitset<MaxChoices> cards;
    std::vector<std::string> resources;
    try {
        auto base=read(PresentationResource);
        if(base.maps.size()>16)return false;
        for (std::size_t index=0;index<voteMaps.size();++index) {
            const auto& [id,name]=voteMaps[index];
            const auto* card=base.Find(id);
            if (RequiredCatalog(id)==VoteCatalog::Base && card && card->mapName==name) cards.set(index);
        }
        if (cards.none()) return false;
        resources=Resources(base);
        if(!complete(resources))return false;
        // Each additional tier must preserve the previous identifiers and
        // names. Read only new assets, once, during map setup.
        const auto extend=[&](const char* path,VoteCatalog tier) {
            try {
                auto next=read(path);
                if(!ExtendsPresentation(base,next))return false;
                auto paths=Resources(next,path);
                std::vector<std::string> added;
                std::set_difference(paths.begin(),paths.end(),resources.begin(),resources.end(),
                                    std::back_inserter(added));
                if(!complete(added))return false;
                for(std::size_t index=0;index<voteMaps.size();++index) {
                    const auto& [id,name]=voteMaps[index];
                    const auto* card=next.Find(id);
                    if(RequiredCatalog(id)==tier && card && card->mapName==name)cards.set(index);
                }
                resources.insert(resources.end(),added.begin(),added.end());
                std::sort(resources.begin(),resources.end());
                base=std::move(next);
                return true;
            } catch(const std::exception&) { return false; }
        };
        if(extend(ExpandedPresentationResource,VoteCatalog::Expanded) &&
           extend(EventPresentationResource,VoteCatalog::Events) &&
           extend(ChallengePresentationResource,VoteCatalog::Challenges))
            extend(FinalePresentationResource,VoteCatalog::Finale);
    }
    catch(const std::exception&){return false;}
    if(epoch!=startEpoch)return false;
    for(const auto& path:resources){
        PRECACHE_GENERIC(const_cast<char*>(path.c_str()));if(epoch!=startEpoch)return false;
    }
    const int registered=REG_USER_MSG(MessageName,-1);
    if(epoch!=startEpoch||registered<64||registered>255)return false;
    availableCards = cards;
    message = registered;
    return true;
}
bool CSOL_StartScenarioMapVote(RulesProfile profile, unsigned seconds)
{
    if (!OriginalServiceMode(profile)) return false;
    if (busy || availableCards.none() || vote.State()==Phase::Open || !gpGlobals || generation==UINT32_MAX ||
        !g_engfuncs.pfnLoadFileForMe || !g_engfuncs.pfnFreeFile ||
        !g_engfuncs.pfnIsMapValid || message<64 || message>255) return false;
    const std::string currentMap=STRING(gpGlobals->mapname);
    if (!ValidMapName(currentMap)) return false;
    const auto startEpoch=epoch;
    struct Guard { Guard(){busy=true;}~Guard(){busy=false;} } guard;
    const auto release=g_engfuncs.pfnFreeFile;
    int length{};
    std::unique_ptr<unsigned char,decltype(release)> bytes(
        g_engfuncs.pfnLoadFileForMe("resource/maplist.csv",&length),release);
    if (epoch!=startEpoch || !bytes || length<=0 || length>8*1024*1024) return false;
    MapCatalog catalog;ConfigError error;
    if (!ReadMapCatalog({reinterpret_cast<const char*>(bytes.get()),std::size_t(length)},catalog,error)) return false;
    AppendHostEventMaps(catalog);
    std::vector<Choice> candidates;
    for (std::size_t index = 0; index < voteMaps.size(); ++index)
    {
        if (!availableCards.test(index)) continue;
        const auto& [id, name] = voteMaps[index];
        if (profile == RulesProfile::Classic)
        {
            const auto* original = FindClassicMap(id);
            if (!original || !g_engfuncs.pfnGetFileSize || !ClassicFilesPresent(*original,
                [&](const char* file) { return epoch == startEpoch && g_engfuncs.pfnGetFileSize(file) > 0; })) continue;
        }
        if (id == TrapgateTicket)
        {
            // A bare client BSP has no player starts and no navigation.
            const auto present = [&](const char* path) {
                return g_engfuncs.pfnGetFileSize && g_engfuncs.pfnGetFileSize(path) > 0 && epoch == startEpoch;
            };
            if (!present("maps/zs_trapgate.nav") || (profile != RulesProfile::Classic &&
                (!present("maps/zbs_sp_zs_trapgate.cso") || !present("maps/zbs_difficulty_zs_trapgate.cso")))) continue;
        }
        const auto* variant = FindSurvivalMapVariant(id);
        const char* bsp = variant ? variant->bsp : name;
        const auto* entry=catalog.Find(variant ? variant->mapId : id);
        // The vote selects a row by numeric ID (the winner carries it to the
        // level change), so a file name listed twice is still selectable.
        if (!entry || entry->fileName!=bsp) continue;
        const int subtype=entry->scenarioType;
        if (!CCSOLScenarioGameplay::SupportsMap(bsp,subtype)) continue;
        const bool exists=IS_MAP_VALID(const_cast<char*>(bsp))!=FALSE;
        if (epoch!=startEpoch) return false;
        if (!exists) continue;
        MapResources map;ResourceError loadError;
        const bool loaded=map.BeginMapFromCatalog(profile,bsp,
            {g_engfuncs.pfnLoadFileForMe,g_engfuncs.pfnFreeFile},loadError,id);
        if (epoch!=startEpoch) return false;
        if (loaded) candidates.push_back({id,name});
    }
    if (std::none_of(candidates.begin(),candidates.end(),
        [](const Choice& choice){return RequiredCatalog(choice.id)==VoteCatalog::Base;})) return false;
    if (!vote.Begin(generation+1,candidates,currentMap,gpGlobals->time,seconds)) return false;
    ++generation;recipients={};
    return true;
}

std::optional<Choice> CSOL_UpdateScenarioMapVote()
{
    if (busy || sending || !gpGlobals || vote.State()==Phase::Idle) return {};
    const auto activeEpoch=epoch;
    const double now=gpGlobals->time;
    if (!std::isfinite(now) || now<0) return {};
    struct Guard { Guard(){busy=true;}~Guard(){busy=false;} } guard;
    for (unsigned slot=1;slot<=MaxPlayers;++slot)
    {
        auto* entity=INDEXENT(slot);
        const auto token=Identity(entity);
        if (epoch!=activeEpoch) return {};
        auto& recipient=recipients[slot-1];
        if (recipient.token!=token)
        {
            if (recipient.token) vote.Disconnect(slot,recipient.token);
            recipient={};recipient.token=token;
            if (token) vote.Connect(slot,token);
        }
    }
    std::optional<Choice> winner;
    if (vote.State()==Phase::Open && vote.View(0,0,now).seconds==0)
    {
        if (!g_engfuncs.pfnRandomLong) return {};
        const auto tie=std::uint32_t(RANDOM_LONG(0,INT_MAX));
        if (epoch!=activeEpoch) return {};
        winner=vote.Finish(now,tie);
    }
    for (unsigned slot=1;slot<=MaxPlayers;++slot)
    {
        auto& recipient=recipients[slot-1];
        if (!recipient.token) continue;
        const auto snapshot=vote.View(slot,recipient.token,now);
        if (snapshot.revision==recipient.revision && snapshot.seconds==recipient.seconds) continue;
        // At most four reliable snapshots per second during the ballot. Phase
        // transitions bypass the throttle. User command spam cannot flood it.
        if (snapshot.phase==Phase::Open && recipient.sentAt>=0 && now-recipient.sentAt<0.25) continue;
        auto* entity=INDEXENT(slot);const auto token=Identity(entity);
        if (epoch!=activeEpoch) return {};
        if (token!=recipient.token) continue;
        if (Send(entity,recipient.catalog==VoteCatalog::Finale?snapshot:LegacyView(snapshot,recipient.catalog)))
        {
            if (epoch!=activeEpoch) return {};
            recipient.revision=snapshot.revision;recipient.seconds=snapshot.seconds;recipient.sentAt=now;
        }
    }
    return epoch==activeEpoch ? winner : std::nullopt;
}

bool CSOL_ScenarioMapVoteCommand(edict_t* entity,const char* command)
{
    if (!command) return false;
    const auto requested = !std::strcmp(command,FinaleVoteCommand) ? VoteCatalog::Finale :
        !std::strcmp(command,ChallengeVoteCommand) ? VoteCatalog::Challenges :
        !std::strcmp(command,EventVoteCommand) ? VoteCatalog::Events :
        !std::strcmp(command,ExpandedVoteCommand) ? VoteCatalog::Expanded : VoteCatalog::Base;
    const bool negotiation = requested!=VoteCatalog::Base;
    if (!negotiation && std::strcmp(command,CommandName)) return false;
    if (busy || !gpGlobals || CMD_ARGC()!=(negotiation?2:3)) return true;
    const auto activeEpoch=epoch;
    std::uint32_t nonce{};std::uint16_t id{};
    if (!Number(CMD_ARGV(1),nonce) || (!negotiation && !Number(CMD_ARGV(2),id))) return true;
    const auto token=Identity(entity);
    if (!token || epoch!=activeEpoch) return true;
    const int slot=ENTINDEX(entity);
    if (slot<1 || slot>int(MaxPlayers) || epoch!=activeEpoch) return true;
    auto& recipient=recipients[slot-1];
    if (negotiation) {
        if (recipient.token==token && requested>recipient.catalog && vote.State()==Phase::Open &&
            nonce==vote.Generation() && vote.View(0,0,gpGlobals->time).seconds) {
            recipient.catalog=requested;
            recipient.revision=0;recipient.sentAt=-1;
        }
        return true;
    }
    if (RequiredCatalog(id) > (recipient.token==token ? recipient.catalog : VoteCatalog::Base)) return true;
    vote.Connect(unsigned(slot),token);
    vote.Cast(unsigned(slot),token,nonce,id,gpGlobals->time);
    return true;
}
bool CSOL_ScenarioMapVoteActive(){return vote.State()==Phase::Open;}
void CSOL_CancelScenarioMapVote(){vote.Cancel();}
void CSOL_ResetScenarioMapVote()
{
    ++epoch;
    vote.Reset();
    recipients = {};
    message = 0;
    availableCards.reset();
}
