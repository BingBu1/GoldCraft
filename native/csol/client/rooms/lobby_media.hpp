// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../../image_codec.hpp"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <vector>
#include <windows.h>
#include <compressapi.h>
#include <immintrin.h>

namespace csol::client::roomsui::lobby {
using Bytes=std::span<const std::byte>;
struct Part { std::uint16_t x,y,w,h; };
inline constexpr int ArtWidth=2048,ArtHeight=1024,MovieW=512,MovieH=384;
inline constexpr unsigned Frames=242,FrameMs=40,FrameSize=MovieW*MovieH*3/2;
inline void Check(bool value) {
    if (!value) throw std::runtime_error("invalid lobby resource");
}

struct Reader {
    Bytes left;
    Bytes Take(std::size_t count) {
        Check(count<=left.size());
        auto bytes=left.first(count);
        left=left.subspan(count);
        return bytes;
    }
    template<typename T> T Read() {
        T result;
        std::memcpy(&result,Take(sizeof(result)).data(),sizeof(T));
        return result;
    }
};

class Movie {
    // All offsets and every 8-byte lane are checked before the first upload.
    // No frame retains a pointer into the previous frame or into a temporary.
    struct Delta {unsigned offset,count;};
    std::array<Delta,Frames> frames_{};
    std::vector<std::byte> stream_,planes_;
    unsigned current_{};
    std::uint64_t origin_{};

    static unsigned Index(const std::byte* address) {
        std::uint16_t value;
        std::memcpy(&value,address,2);
        return value;
    }
    void Apply(Delta frame) {
        const auto* keys=stream_.data()+frame.offset;
        const auto* src=keys+2*frame.count;
        for (unsigned i=0;i<frame.count;++i) {
            auto* dst=planes_.data()+Index(keys+i*2)*8;
            const auto before=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(dst));
            const auto diff=_mm_loadl_epi64(reinterpret_cast<const __m128i*>(src+8*i));
            _mm_storel_epi64(reinterpret_cast<__m128i*>(dst),_mm_add_epi8(before,diff));
        }
    }
    // Studio-range BT.601. Chroma is shared by a 2x2 cell. Keep the 32-bit
    // intermediates until the final clamp to preserve all eight colour bits.
    void Convert() {
        auto expand=[](const std::byte* p) {
            int word;
            std::memcpy(&word,p,4);
            const auto four=_mm_cvtsi32_si128(word);
            return _mm256_sub_epi32(_mm256_cvtepu8_epi32(_mm_unpacklo_epi8(four,four)),_mm256_set1_epi32(128));
        };
        auto mul=[](__m256i v,int n) {return _mm256_mullo_epi32(v,_mm256_set1_epi32(n));};
        auto limit=[](__m256i v) {
            return _mm256_min_epi32(_mm256_set1_epi32(255),
                _mm256_max_epi32(_mm256_setzero_si256(),_mm256_srai_epi32(v,8)));
        };
        constexpr unsigned plane=MovieW*MovieH;
        auto* output=image.RGBA.data();
        auto* y=planes_.data();
        for (int row=0;row<MovieH;row+=2) {
            for (int x=0;x<MovieW;x+=8) {
                const auto* uv=y+plane+(row/2)*(MovieW/2)+x/2;
                const auto u=expand(uv),v=expand(uv+plane/4);
                const auto r=mul(v,409),g=_mm256_add_epi32(mul(u,-100),mul(v,-208)),b=mul(u,516);
                for (int dy=0;dy<2;++dy) {
                    const int i=(row+dy)*MovieW+x;
                    const auto yy=_mm256_cvtepu8_epi32(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(y+i)));
                    const auto value=_mm256_add_epi32(mul(yy,298),_mm256_set1_epi32(128-16*298));
                    const auto red=limit(_mm256_add_epi32(value,r));
                    const auto green=_mm256_slli_epi32(limit(_mm256_add_epi32(value,g)),8);
                    const auto blue=_mm256_slli_epi32(limit(_mm256_add_epi32(value,b)),16);
                    const auto rgb=_mm256_or_si256(red,_mm256_or_si256(green,blue));
                    _mm256_storeu_si256(reinterpret_cast<__m256i*>(output+i*4),_mm256_or_si256(rgb,_mm256_set1_epi32(-16777216)));
                }
            }
        }
    }
public:
    Image image{};
    void Init(Bytes packed,unsigned raw) {
        Check(raw>=FrameSize && raw<=8u*1024*1024 && !packed.empty());
        stream_.resize(raw);
        DECOMPRESSOR_HANDLE handle{};
        Check(CreateDecompressor(COMPRESS_ALGORITHM_LZMS,nullptr,&handle)!=FALSE);
        SIZE_T written{};
        const bool decoded=Decompress(handle,const_cast<std::byte*>(packed.data()),packed.size(),
                                      stream_.data(),raw,&written)!=FALSE;
        CloseDecompressor(handle);
        Check(decoded && written==raw);
        Reader data{stream_};
        const auto initial=data.Take(FrameSize);
        for (unsigned frame=1;frame<Frames;++frame) {
            const auto n=data.Read<unsigned>();
            Check(n<=FrameSize/8);
            frames_[frame]={unsigned(stream_.size()-data.left.size()),n};
            const auto keys=data.Take(n*2);
            unsigned last{};
            for (unsigned i=0;i<n;++i) {
                const auto index=Index(keys.data()+2*i);
                Check(index<FrameSize/8 && (!i || index>last));
                last=index;
            }
            data.Take(n*8);
        }
        Check(data.left.empty());
        planes_.assign(initial.begin(),initial.end());
        image={MovieW,MovieH,std::vector<std::uint8_t>(MovieW*MovieH*4)};
        Convert();
    }
    void Start(std::uint64_t now) {
        origin_=now;
        if (current_) {
            std::memcpy(planes_.data(),stream_.data(),FrameSize);
            current_=0;
            Convert();
        }
    }
    bool Advance(std::uint64_t now) {
        if (stream_.empty() || now<origin_) return false;
        const auto target=unsigned(((now-origin_)/FrameMs)%Frames);
        if (target==current_) return false;
        if (target<current_) {
            std::memcpy(planes_.data(),stream_.data(),FrameSize);
            current_=0;
        }
        while (current_<target) Apply(frames_[++current_]);
        Convert();
        return true;
    }
    Bytes Planes() const {return planes_;}
};

struct Media {
    std::array<Part,179> parts{};
    Movie movie;
    Bytes png,hover;
    void Load(Bytes bytes) {
        Check(bytes.size()<=3u*1024*1024);
        Reader input{bytes};
        Check(!std::memcmp(input.Take(8).data(),"CSOHUB01",8));
        Check(input.Read<std::uint16_t>()==ArtWidth && input.Read<std::uint16_t>()==ArtHeight);
        const auto n=input.Read<std::uint16_t>();
        Check(n==164 && input.Read<std::uint16_t>()==Frames);
        const auto pngSize=input.Read<unsigned>(),waveSize=input.Read<unsigned>();
        const auto raw=input.Read<unsigned>(),packed=input.Read<unsigned>();
        for (unsigned i=0;i<n;++i) {
            const auto id=input.Read<std::uint16_t>();
            auto p=input.Read<Part>();
            Check(id<parts.size() && !parts[id].w && p.w && p.h && p.x && p.y &&
                  p.x+p.w<ArtWidth && p.y+p.h<ArtHeight);
            parts[id]=p;
        }
        for (unsigned i=0;i<parts.size();++i) {
            const bool defined=i<56 || (i>=60 && (i%10<9 || i>=170));
            Check(defined==(parts[i].w!=0));
            if (i<4) Check(parts[i].w==210 && parts[i].h==355);
        }
        png=input.Take(pngSize);
        hover=input.Take(waveSize);
        Check(png.size()>32 && !std::memcmp(png.data(),"\x89PNG\r\n\x1a\n",8) &&
              hover.size()>44 && !std::memcmp(hover.data(),"RIFF",4) && !std::memcmp(hover.data()+8,"WAVE",4));
        auto compressed=input.Take(packed);
        Check(input.left.empty());
        movie.Init(compressed,raw);
    }
};
} // namespace csol::client::roomsui::lobby
