// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/scenario/core/map_vote_presentation.hpp"
#include "../../native/csol/image_codec.hpp"
#include "../../native/csol/scenario/core/classic_survival.hpp"
#include "../../native/csol/scenario/core/map_support.hpp"
#include <algorithm>
#include <set>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>

namespace mv=csol::scenario::map_vote;
unsigned checks{},failures{};
void Check(bool pass,const char* label){++checks;if(!pass){++failures;std::cerr<<"FAIL "<<label<<'\n';}}
std::string Read(const std::filesystem::path& path){std::ifstream in(path,std::ios::binary);return {std::istreambuf_iterator<char>(in),{}};}
int main(int argc,char** argv)
{
    const bool finale=argc==3 && std::string_view(argv[2])=="--finale";
    const bool challenges=finale || (argc==3 && std::string_view(argv[2])=="--challenges");
    const bool events=challenges || (argc==3 && std::string_view(argv[2])=="--events");
    if(argc!=2 && !events && !(argc==3 && std::string_view(argv[2])=="--expanded"))return 2;
    const bool expanded=argc==3;
    const auto* descriptor=finale?mv::FinalePresentationResource:challenges?mv::ChallengePresentationResource:events?mv::EventPresentationResource:
        expanded?mv::ExpandedPresentationResource:mv::PresentationResource;
    const std::filesystem::path root=argv[1];const auto text=Read(root/descriptor);
    const auto p=mv::ParsePresentation(text);
    Check(p.width==932&&p.height==510,"original default container932x510");
    Check(p.font=="DFYuanW9-GB"&&p.fontSize==16&&p.fontWeight==0,"actual Default16 scheme");
    Check(p.columns==3&&p.strideX==210&&p.strideY==147,"original continuous three-column card grid");
    Check(p.list.x==53&&p.list.y==19&&p.list.w==638&&p.list.h==432,"original list viewport");
    Check(p.scrollbar.x==676&&p.scrollbar.y==19&&p.scrollbar.w==14&&p.scrollbar.h==431,"original scrollbar rectangle");
    Check(p.info.x==698&&p.info.y==19&&p.info.w==206&&p.info.h==432,"original information panel");
    Check(p.card.w==200&&p.card.h==134&&p.cardImage.h==97&&p.cardLabel.w==170,"actual modern card layout");
    Check(p.confirm.x==715&&p.confirm.y==352&&p.confirm.w==172&&p.confirm.h==41,"original GlowButton placement");
    using namespace csol::scenario;
    static_assert(HasMapGameplay("zs_chaos", 4) && !HasMapGameplay("zs_chaos", 1));
    static_assert(HasMapGameplay("zs_nightmare", 1) && !HasMapGameplay("zs_nightmare", 4));
    const bool classics=p.maps.size()!=7;
    const bool later=p.maps.size()>10;
    static_assert(HasMapGameplay("zs_nightmare_event",1) && HasMapGameplay("zs_nightmare_lightzombie",1));
    static_assert(!HasMapGameplay("zs_nightmare_event",4) && !HasMapGameplay("zs_nightmare_lightzombie",0));
    Check(expanded?p.maps.size()==(finale?30u:challenges?29u:events?20u:18u):(p.maps.size()==7||p.maps.size()==10||p.maps.size()==14),
        "base catalog stays within the old client limit, expansions append four, two and nine cards");
    constexpr std::pair<int,const char*> maps[]{
        {74,"zs_lostcity"},{75,"zs_2gate"},{76,"zs_trap"},{77,"zs_lastclue"},
        {85,"zs_chaos"},{98,"zs_deadend"},{101,"zs_nightmare"},{106,"zs_trace"},
        {113,"zs_decoy"},{146,"zs_evacuate1"},{255,"at_attack"}};
    std::set<std::string> artwork;
    for(const auto& [id,name]:maps){
        const auto* card=p.Find(id);
        if(id>=106 && !later){Check(!card,"historical catalog excludes later maps");continue;}
        Check(card && card->mapName==name,"map ID names the expected BSP");
        if(card)artwork.insert(Read(root/card->thumbnail.path));
    }
    for(const auto& variant:ClassicSurvivalMaps){
        const auto* card=p.Find(variant.voteId);
        const auto* base=p.Find(variant.mapId);
        Check(classics?(card && base && card->mapName==variant.tableName &&
            card->thumbnail.path==base->thumbnail.path):!card,"classic rule card uses the base artwork");
    }
    for(const auto& variant:LegacyDifficultyMaps){
        const auto* card=p.Find(variant.voteId);
        Check(expanded?(card && card->mapName==variant.tableName):!card,"old difficulty ID belongs to expanded catalogs");
        if(card){
            Check(card->detail.path==card->thumbnail.path,"old difficulty preview matches the card");
            Check(artwork.insert(Read(root/card->thumbnail.path)).second,"old difficulty picture has distinct bytes");
        }
    }
    if(expanded){
        constexpr std::pair<int,const char*> names[]{
            {16074,"失落之城·原版50关"},{16075,"黑暗之门·原版20关"},{16076,"地狱围栏·原版50关"},
            {16086,"失落之城·入门20关"},{16079,"失落之城·噩梦20关"},
            {16087,"黑暗之门·入门20关"},{16080,"黑暗之门·噩梦20关"}};
        for (const auto& [id,title] : names) {
            const auto* card=p.Find(id);
            Check(card && card->name==title,"survival variant label matches its actual round table");
            if(card && IsLegacyDifficultyVoteId(id))
                Check(card->description.find(id==16086 || id==16087 ? "(入门)" : "(噩梦)")!=std::string::npos,
                    "legacy detail shows the matching original tier");
        }
        const auto base=mv::ParsePresentation(Read(root/mv::PresentationResource));
        Check(base.maps.size()+std::size(LegacyDifficultyMaps)+(finale?12:challenges?11:events?2:0)==p.maps.size(),"extensions preserve a complete base");
        if(events) {
            const auto v2=mv::ParsePresentation(Read(root/mv::ExpandedPresentationResource));
            Check(mv::ExtendsPresentation(v2,p),"event menu preserves every earlier identifier");
            const auto* normal=p.Find(101);
            Check(normal && normal->name=="噩梦之末·原版5关","ordinary Nightmare is still five stages");
            for(const auto& [id,name] : std::array{std::pair{60101,"噩梦之末·泰迪熊6关"},
                                                   std::pair{60102,"噩梦之末·僵尸少女6关"}}) {
                const auto* card=p.Find(id);
                const auto* bsp=id==60101?"zs_nightmare_event":"zs_nightmare_lightzombie";
                Check(card && card->mapName==bsp && card->name==name &&
                    card->thumbnail.path==std::string("gfx/csol/mapvote/v1/map-")+bsp+".tga" &&
                    card->detail.path==card->thumbnail.path,"each event has its original image, title and sixth stage");
            }
        }
        for(const auto& original:base.maps){
            const auto* card=p.Find(original.id);
            Check(card && card->mapName==original.mapName && ((events && card->id==101) || card->name==original.name) &&
                card->thumbnail.path==original.thumbnail.path && card->detail.path==original.detail.path,
                "v2 preserves the base ID, label and images");
        }
    }
    if(challenges) {
        Check(mv::ExtendsPresentation(mv::ParsePresentation(Read(root/mv::EventPresentationResource)),p),
              "v4 preserves every v3 identifier");
        for(const auto& c:ChallengeMaps) {
            const auto* card=p.Find(c.voteId);
            Check(card && card->mapName==c.tableName && card->description.find("本服自定义")!=std::string::npos &&
                card->description.find("第 "+std::to_string(c.grade)+" 档")!=std::string::npos,
                "challenge preview identifies the local grade");
        }
        const auto* card=p.Find(117);
        Check(card && card->mapName=="zs_angra" && card->name=="母巢之战·原版" &&
            card->description.find("追击安格拉")!=std::string::npos,"original map 117 localization");
    }
    if(finale) {
        const auto* card=p.Find(60209);
        Check(mv::ExtendsPresentation(mv::ParsePresentation(Read(root/mv::ChallengePresentationResource)),p)
            && card && card->mapName=="zs_trapgate" && card->name=="灾厄之章Ⅲ(终章)" &&
            card->description.find("20 关")!=std::string::npos && card->thumbnail.path==card->detail.path,
            "v5 adds the finale while retaining all v4 choices");
    }
    const auto resources=mv::Resources(p,descriptor);
    Check(resources.size()==(finale?78u:challenges?77u:events?70u:expanded?68u:later?64u:60u),"deduplicated download closure");
    Check(std::count(resources.begin(),resources.end(),descriptor)==1 &&
        std::find(resources.begin(),resources.end(),expanded?mv::PresentationResource:mv::ExpandedPresentationResource)==resources.end(),
        "download list includes only the requested descriptor");
    for(const auto& resource:resources){
        const auto bytes=Read(root/resource);Check(!bytes.empty(),"each declared resource exists and is nonempty");
        if(resource.ends_with(".tga")){
            const auto image=csol::DecodeTGA({reinterpret_cast<const std::byte*>(bytes.data()),bytes.size()});
            Check(image.Width>0&&image.Height>0&&image.RGBA.size()==std::size_t(image.Width)*image.Height*4,"original TGA decodes");
        }
    }
    const auto malformed=[&](std::string invalid){try{mv::ParsePresentation(invalid);return false;}catch(const std::exception&){return true;}};
    Check(malformed("{}"),"missing required fields rejected");
    auto invalid=text;auto at=invalid.find("gfx/csol/mapvote/v1/");invalid.replace(at,19,"../unsafe/");
    Check(malformed(invalid),"resource traversal rejected");
    invalid=text;at=invalid.find("\"fontSize\":16");invalid.replace(at,13,"\"fontSize\":0");
    Check(malformed(invalid),"invalid font rejected");
    invalid=text;at=invalid.find("\"width\":932");invalid.replace(at,11,"\"width\":400");
    Check(malformed(invalid),"controls outside container rejected");
    std::cout<<checks<<" checks, "<<failures<<" failures\n";return failures?1:0;
}
