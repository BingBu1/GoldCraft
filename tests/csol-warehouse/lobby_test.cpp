// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/client/rooms/lobby_media.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <fcntl.h>
#include <io.h>

using namespace csol::client::roomsui::lobby;

int main(int argc,char** argv) {
    Check(argc==2 && _setmode(_fileno(stdin),_O_BINARY)!=-1);
    std::ifstream f(argv[1],std::ios::binary|std::ios::ate);
    Check(f && f.tellg()>0 && f.tellg()<3*1024*1024);
    std::vector<std::byte> input(std::size_t(f.tellg()));
    f.seekg(0);
    Check(bool(f.read(reinterpret_cast<char*>(input.data()),input.size())));
    using Clock=std::chrono::steady_clock;
    auto start=Clock::now();
    Media media;
    media.Load(input);
    const double cold=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
    auto& movie=media.movie;
    movie.Start(19);
    auto* base=movie.image.RGBA.data();
    std::vector<unsigned char> raw(FrameSize);
    for (unsigned i=0;i<Frames;++i) {
        const auto when=19+i*FrameMs;
        Check(movie.Advance(when)==(i!=0) && !movie.Advance(when+FrameMs-1));
        Check(std::fread(raw.data(),1,raw.size(),stdin)==raw.size());
        Check(!std::memcmp(movie.Planes().data(),raw.data(),raw.size()));
        // Independent scalar reference for every converted pixel.
        for (int y=0;y<MovieH;++y) for (int x=0;x<MovieW;++x) {
            constexpr unsigned area=MovieW*MovieH;
            const auto offset=area+(y/2)*(MovieW/2)+x/2;
            const int c=298*(int(raw[y*MovieW+x])-16)+128;
            const int u=int(raw[offset])-128,v=int(raw[offset+area/4])-128;
            const auto* out=movie.image.RGBA.data()+4*(y*MovieW+x);
            auto byte=[](int n) {return std::clamp(n>>8,0,255);};
            Check(out[0]==byte(c+409*v) && out[1]==byte(c-100*u-208*v) && out[2]==byte(c+516*u) && out[3]==255);
        }
    }
    Check(std::fgetc(stdin)==EOF && movie.Advance(19+Frames*FrameMs));
    const auto initial=movie.image.RGBA;
    Check(movie.Advance(19+93*FrameMs));
    movie.Start(0);
    Check(movie.image.RGBA==initial);
    std::array<double,Frames*4> samples{};
    unsigned count=0;
    for (auto& ms:samples) {
        const auto before=Clock::now();
        Check(movie.Advance(++count*FrameMs));
        ms=std::chrono::duration<double,std::micro>(Clock::now()-before).count();
        Check(base==movie.image.RGBA.data());
    }
    std::sort(samples.begin(),samples.end());
    Check(initial==movie.image.RGBA);
    unsigned rejected{};
    auto reject=[&](Bytes data) {
        try {Media invalid;invalid.Load(data);}
        catch (const std::runtime_error&) {++rejected;return;}
        Check(false);
    };
    for (unsigned n=0;n<64;++n) reject(Bytes(input).first(input.size()*n/64));
    for (unsigned at:{0u,8u,10u,12u,14u,19u,23u,27u,31u,33u,39u}) {
        input[at]^=std::byte{255};
        reject(input);
        input[at]^=std::byte{255};
    }
    std::printf("%u frames; %u pixels; %u rejected malformed; cold %.2f ms, median/p95 %.1f/%.1f us (CPU only)\n",
        Frames,Frames*MovieW*MovieH,rejected,cold,samples[samples.size()/2],samples[samples.size()*95/100]);
}
