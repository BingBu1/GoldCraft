// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../character_menu.hpp"
#include <cstdint>
#include <vector>

namespace csol::scenario::map_vote {
inline constexpr char PresentationResource[]="models/csol/mapvote_v1.json";
inline constexpr char ExpandedPresentationResource[]="models/csol/mapvote_v2.json";
inline constexpr char EventPresentationResource[]="models/csol/mapvote_v3.json";
inline constexpr char ChallengePresentationResource[]="models/csol/mapvote_v4.json";
inline constexpr char FinalePresentationResource[]="models/csol/mapvote_v5.json";
struct MapArtwork {
    std::uint16_t id{};
    std::string mapName,name,description;
    MenuTexture thumbnail,detail;
};
struct Presentation {
    int width{},height{},fontSize{},fontWeight{},columns{},rows{},strideX{},strideY{};
    std::string font,fontResource;
    MenuRect list,info,preview,confirm,close,scrollbar;
    MenuRect card,cardImage,cardLabel;
    std::array<std::array<MenuTexture,9>,3> cards;
    std::array<MenuTexture,9> frame,infoBackground;
    std::array<std::array<MenuTexture,3>,3> buttons;
    std::array<MenuTexture,3> closeImages;
    std::array<MenuTexture,3> scrollThumb;
    std::vector<MapArtwork> maps;
    const MapArtwork* Find(std::uint16_t id) const;
};
// An extension may change labels and artwork but cannot drop or rebind
// a previously negotiated map. Both peers enforce this during cold load.
inline bool ExtendsPresentation(const Presentation& previous,const Presentation& next)
{
    if(next.maps.size()<=previous.maps.size())return false;
    for(const auto& old : previous.maps) {
        const auto* card=next.Find(old.id);
        if(!card || card->mapName!=old.mapName)return false;
    }
    return true;
}
Presentation ParsePresentation(std::string_view json);
std::vector<std::string> Resources(const Presentation& presentation,
    const char* descriptor = PresentationResource);
}
