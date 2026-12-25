// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "layout.hpp"
#include "../../image_codec.hpp"
#include <windows.h>

namespace csol::client::roomsui {

struct Picture {
    int id{},w{},h{};
};
using FrameSkin=std::array<Picture,9>;
using Strip=std::array<Picture,3>;
enum class Glyph : unsigned {Home,List,Server,Leave,Refresh,Close,Messages,Players,Count};

// Owns only procedural VGUI textures. This instance belongs to the lobby,
// never to an active map or to the server-driven map-vote session.
class Artwork final {
    static constexpr unsigned Icons=unsigned(Glyph::Count);
    // 68 ballot images, background, badge, wordmark, header, entrances and alpha ramps.
    std::array<int,68+4+4+Icons+2> handles_{};
    std::size_t used_{};
    HMODULE module_{};
    bool attempted_{},loaded_{},fontFailed_{};
    Picture Upload(const csol::Image& image);
public:
    Artwork()=default;
    Artwork(const Artwork&)=delete;
    Artwork& operator=(const Artwork&)=delete;
    ~Artwork();
    void Prepare(HMODULE module);
    bool RestoreFont();
    bool HasFont() const;
    void Release();
    bool Ready() const {return loaded_;}
    Picture background{},badge{},mark{},header{},shadeTop{},shadeBottom{};
    std::array<Picture,4> entrances{};
    std::array<Picture,Icons> glyphs{};
    FrameSkin frame{},info{};
    std::array<FrameSkin,3> cards{};
    std::array<Strip,3> buttons{};
    Strip close{},scroll{};
    std::array<Picture,layout::TicketCount> maps{};
    std::array<std::array<wchar_t,48>,layout::TicketCount> titles{};
    std::array<layout::Description,layout::TicketCount> descriptions{};
    const wchar_t* Title(unsigned index) const {
        return loaded_?titles[index].data():bing::rooms::Maps[index].title;
    }
};

} // namespace csol::client::roomsui
