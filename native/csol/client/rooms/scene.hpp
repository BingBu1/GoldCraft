// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "layout.hpp"
#include "lobby_media.hpp"
#include <memory>
#include "../../image_codec.hpp"
#include <windows.h>

namespace csol::client::roomsui {

struct Picture {
    int id{},w{},h{};
};

Image InventoryPhoto(std::span<const std::byte> bytes,unsigned width,unsigned height);

struct InventoryArt {
    static constexpr unsigned FirstWeapon=2048;
    struct Region {std::uint16_t x{},y{},w{},h{};};
    Picture texture{};
    std::array<Region,FirstWeapon+1024> parts{};
    std::array<std::span<const std::byte>,2> sounds{};
    bool soundPlaying{};
    bool Ready() const {return texture.id!=0;}
    void Play(bool tab);
};

using FrameSkin=std::array<Picture,9>;
using Strip=std::array<Picture,3>;
// All uploads belong to the lobby, independent of server resource reloads.
class Artwork final {
    // RoomLink's ballot, the inventory, the desktop and one lobby atlas.
    static constexpr unsigned VoteTextures=75;
    std::array<int,VoteTextures+3> handles_{};
    std::size_t used_{};
    HMODULE module_{};
    bool attempted_{},loaded_{},fontFailed_{};
    Picture Upload(const csol::Image& image);
    void PrepareInventory();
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
    InventoryArt inventory;
    bool AdvanceDesktop(std::uint64_t now);
    void Hover();
    bool HasLobby() const {return artwork.id!=0 && media!=nullptr;}
    std::unique_ptr<lobby::Media> media;
    Picture background{},artwork{};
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
