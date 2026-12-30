// SPDX-License-Identifier: GPL-3.0-or-later
#include "../runtime.hpp"
#include "../resource_refresh.hpp"
#include "../../scenario/core/map_vote_presentation.hpp"
#include "scene.hpp"
#include <vgui_controls/Controls.h>
#include <wincodec.h>
#include <mmsystem.h>
#include <cstring>
#include <future>
#include <wrl/client.h>
#include <stdexcept>
#include <string_view>

namespace csol::client::roomsui {
namespace {
namespace vote=csol::scenario::map_vote;
using Bytes=std::span<const std::byte>;
using Microsoft::WRL::ComPtr;
void* embeddedFont{};

Bytes Resource(HMODULE module,unsigned id) {
    if (!module) return {};
    auto item=FindResourceW(module,MAKEINTRESOURCEW(id),MAKEINTRESOURCEW(10));
    if (!item) return {};
    auto length=SizeofResource(module,item);
    auto data=static_cast<const std::byte*>(LockResource(LoadResource(module,item)));
    return data?Bytes{data,length}:Bytes{};
}

Image DecodePhoto(Bytes bytes,unsigned width,unsigned height) {
    unsigned step{};
    auto check=[&](HRESULT result) {
        ++step;
        if (FAILED(result)) {
            char message[76]{};
            sprintf_s(message,"lobby image decode failed at step %u (0x%08lX)",step,static_cast<unsigned long>(result));
            throw std::runtime_error(message);
        }
    };
    if (bytes.empty() || bytes.size()>4*1024*1024) throw std::runtime_error("invalid lobby backdrop");
    auto co=CoInitializeEx(nullptr,COINIT_APARTMENTTHREADED);
    struct ComScope {bool owned;~ComScope(){if (owned) CoUninitialize();}} scope{SUCCEEDED(co)};
    if (co!=RPC_E_CHANGED_MODE) check(co);
    ComPtr<IWICImagingFactory> wic;
    check(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)));
    ComPtr<IWICStream> stream;
    check(wic->CreateStream(&stream));
    check(stream->InitializeFromMemory(reinterpret_cast<BYTE*>(const_cast<std::byte*>(bytes.data())),DWORD(bytes.size())));
    ComPtr<IWICBitmapDecoder> decoder;
    check(wic->CreateDecoderFromStream(stream.Get(),nullptr,WICDecodeMetadataCacheOnDemand,&decoder));
    ComPtr<IWICBitmapFrameDecode> bitmap;
    check(decoder->GetFrame(0,&bitmap));
    Image image;
    check(bitmap->GetSize(&image.Width,&image.Height));
    if (image.Width!=width || image.Height!=height) throw std::runtime_error("lobby photo size mismatch");
    ComPtr<IWICFormatConverter> converter;
    check(wic->CreateFormatConverter(&converter));
    check(converter->Initialize(bitmap.Get(),GUID_WICPixelFormat32bppRGBA,WICBitmapDitherTypeNone,nullptr,
                               0,WICBitmapPaletteTypeCustom));
    image.RGBA.resize(std::size_t(image.Width)*image.Height*4);
    check(converter->CopyPixels(nullptr,image.Width*4,UINT(image.RGBA.size()),image.RGBA.data()));
    return image;
}
}

Image InventoryPhoto(std::span<const std::byte> bytes,unsigned width,unsigned height) {
    return DecodePhoto(bytes,width,height);
}

Picture Artwork::Upload(const Image& image) {
    if (used_==handles_.size() || image.RGBA.empty()) throw std::runtime_error("invalid room texture");
    auto* s=vgui::surface();
    int id=s->CreateNewTextureID(true);
    if (!id) throw std::runtime_error("room texture allocation failed");
    handles_[used_++]=id;
    s->DrawSetTextureRGBA(id,image.RGBA.data(),int(image.Width),int(image.Height),1,true);
    return {id,int(image.Width),int(image.Height)};
}

void Artwork::PrepareInventory() {
    // This resource belongs to CSOLSupport itself. The adjacent RoomLink
    // component is not replaced, probed for new files or required to change.
    HMODULE owner{};
    if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCWSTR>(&embeddedFont),&owner)) return;
    const auto data=Resource(owner,2301);
    if (data.empty()) return;
    auto check=[](bool valid) {
        if (!valid) throw std::runtime_error("invalid local inventory artwork");
    };
    check(data.size()>=24 && data.size()<=4*1024*1024 && !std::memcmp(data.data(),"CSOINV01",8));
    auto u16=[&](std::size_t offset) {
        std::uint16_t n;
        std::memcpy(&n,data.data()+offset,sizeof(n));
        return n;
    };
    const auto width=u16(8),height=u16(10),count=u16(12),weapons=u16(14);
    const auto size=std::uint32_t(u16(16))|(std::uint32_t(u16(18))<<16);
    const auto click=u16(20),tab=u16(22);
    const auto start=24u+10u*count;
    check(width==2048 && height==2048 && count==213 && weapons==81 && size>0 &&
        start<=data.size() && size<=data.size()-start && click>44 && tab>44 &&
        start+size+click+tab==data.size());
    unsigned cards{};
    for (unsigned pos=24;pos<start;pos+=10) {
        const auto index=u16(pos);
        check(index<inventory.parts.size() && !inventory.parts[index].w);
        const InventoryArt::Region region{u16(pos+2),u16(pos+4),u16(pos+6),u16(pos+8)};
        check(region.w && region.h && region.x+region.w<=width && region.y+region.h<=height);
        inventory.parts[index]=region;
        cards+=index>=InventoryArt::FirstWeapon;
    }
    check(cards==weapons);
    inventory.sounds[0]=data.subspan(start+size,click);
    inventory.sounds[1]=data.subspan(start+size+click,tab);
    for (auto sound:inventory.sounds)
        check(!std::memcmp(sound.data(),"RIFF",4) && !std::memcmp(sound.data()+8,"WAVE",4));
    inventory.texture=Upload(DecodePhoto(data.subspan(start,size),width,height));
}

void InventoryArt::Play(bool tab) {
    // Both WAVs remain owned by the loaded module until Artwork::Release.
    if (!Ready()) return;
    const auto wave=reinterpret_cast<LPCWSTR>(sounds[tab?1:0].data());
    if (PlaySoundW(wave,nullptr,SND_MEMORY|SND_ASYNC|SND_NODEFAULT|SND_NOSTOP))
        soundPlaying=true;
}

void Artwork::Prepare(HMODULE module) {
    if (attempted_) return;
    attempted_=true;
    try {
        HMODULE owner{};
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           reinterpret_cast<LPCWSTR>(&embeddedFont),&owner);
        // The worker owns only its local buffers and reads from a mapped,
        // immutable resource. Join it here, including on exceptions. VGUI,
        // WIC, font registration and the engine stay on the UI thread.
        const auto hub=Resource(owner,2303);
        std::future<std::unique_ptr<lobby::Media>> unpack;
        if (!hub.empty())
            unpack=std::async(std::launch::async,[hub] {
                auto result=std::make_unique<lobby::Media>();
                result->Load(hub);
                return result;
            });
        // R14 can show GameUI before ANY connection or cache mount. A supplied
        // .res belongs to the already verified, adjacent RoomLink component.
        // Neither server downloads nor the current map supply this artwork.
        const auto data=Resource(module,2100);
        if (data.empty()) throw std::runtime_error("room artwork not installed");
        const auto theme=vote::ParsePresentation({reinterpret_cast<const char*>(data.data()),data.size()});
        auto matches=[](const MenuRect& v,layout::Rect r) {
            return v.x==r.x-layout::Gallery.x && v.y==r.y-layout::Gallery.y && v.w==r.w && v.h==r.h;
        };
        if (theme.width!=layout::Gallery.w || theme.height!=layout::Gallery.h ||
            !matches(theme.list,layout::Grid) || !matches(theme.info,layout::Details) ||
            !matches(theme.preview,layout::DetailImage) || !matches(theme.confirm,layout::AcceptMap) ||
            !matches(theme.scrollbar,layout::Track) || theme.font!="DFYuanW9-GB" || theme.fontSize!=16 ||
            theme.fontWeight!=0 || theme.columns!=layout::Columns ||
            theme.strideX!=layout::StepX || theme.strideY!=layout::StepY ||
            theme.card.w!=layout::CardWidth || theme.card.h!=layout::CardHeight ||
            theme.cardImage.x!=0 || theme.cardImage.y!=0 || theme.cardImage.w!=200 || theme.cardImage.h!=97 ||
            theme.cardLabel.x!=10 || theme.cardLabel.y!=105 || theme.cardLabel.w!=170 ||
            theme.maps.size()!=maps.size()) throw std::runtime_error("unexpected lobby catalog layout");

        auto names=vote::Resources(theme,vote::ChallengePresentationResource);
        std::erase_if(names,[](const auto& name){return !name.ends_with(".tga");});
        std::array<Picture,VoteTextures> images{};
        if (names.size()!=images.size()) throw std::runtime_error("incomplete room texture set");
        for (unsigned i=0;i<images.size();++i) images[i]=Upload(DecodeTGA(Resource(module,2200+i)));
        auto find=[&](const MenuTexture& part) {
            auto it=std::lower_bound(names.begin(),names.end(),part.path);
            if (it==names.end() || *it!=part.path) throw std::runtime_error("unknown room texture");
            auto image=images[it-names.begin()];
            if (part.width!=image.w || part.height!=image.h) throw std::runtime_error("room texture size mismatch");
            return image;
        };
        auto bind=[&](auto& dst,const auto& source) {
            for (unsigned i=0;i<dst.size();++i) dst[i]=find(source[i]);
        };
        bind(frame,theme.frame);
        bind(info,theme.infoBackground);
        bind(scroll,theme.scrollThumb);
        bind(close,theme.closeImages);
        for (unsigned i=0;i<3;++i) {
            bind(cards[i],theme.cards[i]);
            bind(buttons[i],theme.buttons[i]);
        }
        for (unsigned i=0;i<maps.size();++i) {
            const auto index=layout::BallotOrder[i];
            const auto& card=theme.maps[i];
            if (card.id!=bing::rooms::Maps[index].ticket)
                throw std::runtime_error("room / ballot ticket mismatch");
            maps[index]=find(card.thumbnail);
            if (find(card.detail).id!=maps[index].id) throw std::runtime_error("unexpected detail image");
            auto& text=titles[index];
            if (!MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,card.name.c_str(),-1,text.data(),int(text.size())))
                throw std::runtime_error("invalid map title");
            std::string_view remaining=card.description;
            for (auto& line:descriptions[index]) {
                const auto end=remaining.find('\n');
                auto part=remaining.substr(0,end);
                if (!part.empty() && !MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,part.data(),int(part.size()),
                                                           line.data(),int(line.size()-1)))
                    throw std::runtime_error("invalid map description");
                if (end==remaining.npos) {remaining={};break;}
                remaining.remove_prefix(end+1);
            }
            if (!remaining.empty()) throw std::runtime_error("unexpected map description length");
        }
        if (unpack.valid()) {
            media=unpack.get();
            artwork=Upload(DecodePhoto(media->png,lobby::ArtWidth,lobby::ArtHeight));
            background=Upload(media->movie.image);
            media->movie.Start(GetTickCount64());
        } else {
            // Compatibility with local builds without the optional pack.
            background=Upload(DecodePhoto(Resource(module,2101),1920,1080));
        }
        module_=module;
        loaded_=true;
        RestoreFont();
    } catch (const std::exception& e) {
        Release();
        engine.Con_Printf("[Rooms] %s\n",e.what());
    }
    try {PrepareInventory();}
    catch (const std::exception& e) {
        engine.Con_Printf("[Rooms] Inventory unavailable: %s\n",e.what());
    }
}

bool Artwork::AdvanceDesktop(std::uint64_t now) {
    if (!HasLobby() || !media->movie.Advance(now)) return false;
    auto& image=media->movie.image;
    vgui::surface()->DrawSetTextureRGBA(background.id,image.RGBA.data(),int(image.Width),int(image.Height),1,true);
    return true;
}

void Artwork::Hover() {
    if (!HasLobby()) return;
    if (PlaySoundW(reinterpret_cast<LPCWSTR>(media->hover.data()),nullptr,
                   SND_MEMORY|SND_ASYNC|SND_NODEFAULT|SND_NOSTOP))
        inventory.soundPlaying=true;
}

bool Artwork::HasFont() const {return loaded_ && embeddedFont;}

// The resource provider also retires private memory fonts on disconnect.
// Recover only after its transaction, on the UI thread, from this component.
// A missing typeface must not discard usable maps or retry on every frame.
bool Artwork::RestoreFont() {
    if (!loaded_ || embeddedFont || fontFailed_ || !ResourceReadsAllowed()) return false;
    try {
        DWORD count{};
        if (RegisterResourceFont(embeddedFont,nullptr,"DFYuanW9-GB",Resource(module_,2103),&count) && count)
            return true;
    } catch (const std::exception&) {}
    fontFailed_=true;
    engine.Con_Printf("[Rooms] Lobby typeface unavailable, using system text.\n");
    return true;
}

void Artwork::Release() {
    loaded_=false;
    module_=nullptr;
    if (inventory.soundPlaying) PlaySoundW(nullptr,nullptr,0);
    inventory={};
    media.reset();
    background=artwork={};
    while (used_) vgui::surface()->DeleteTextureByID(handles_[--used_]);
    if (embeddedFont) {
        RemoveFontMemResourceEx(embeddedFont);
        embeddedFont=nullptr;
    }
}

Artwork::~Artwork() {Release();}

} // namespace csol::client::roomsui
