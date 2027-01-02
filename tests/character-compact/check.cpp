// SPDX-License-Identifier: GPL-3.0-or-later
// Independent differential reader for packed studio models. Compare the bytes
// that both samplers can fetch, including the endpoint after the final run.
#include "sequence_owners.hpp"
#include "character_compact.hpp"
#include <array>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>

namespace
{
using Data = std::vector<std::byte>;
using View = std::span<const std::byte>;
using U = std::uint32_t;
using namespace csol;
constexpr auto policy = SequenceReadPolicy::AllowUnsupportedTracks;
std::uint64_t sequences, channels, samples, blocked, malformed;
void Check(bool valid, const char* why)
{
    if (!valid) throw std::runtime_error(why);
}
Data File(const std::filesystem::path& path)
{
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    Check(in && in.tellg() > 244 && in.tellg() <= (128 << 20), "Bad input length");
    Data data(static_cast<size_t>(in.tellg()));
    in.seekg(0);
    Check(bool(in.read(reinterpret_cast<char*>(data.data()), data.size())), "Input read failed");
    return data;
}
template<class T = U>
T Get(View data, size_t at)
{
    Check(at <= data.size() && sizeof(T) <= data.size() - at, "Read beyond input");
    T v;
    std::memcpy(&v, data.data() + at, sizeof(v));
    return v;
}
void Same(View x, size_t a, View y, size_t b, size_t length)
{
    Check(a <= x.size() && length <= x.size() - a && b <= y.size() && length <= y.size() - b,
          "Comparison beyond input");
    Check(!std::memcmp(x.data() + a, y.data() + b, length), "Retained bytes differ");
}

// Independently follow both sets of absolute pointers. Relocating the correct
// number of bytes to the wrong mesh can still pass a structural range check.
void CompareGeometry(View x, View y)
{
    auto table = [&](U field, U length) { Same(x, Get(x,field), y, Get(y,field), length); };
    table(144, Get(x,140)*112); // bones
    table(160, Get(x,156)*32);  // hitboxes
    table(176, 104);            // sequence group
    table(200, Get(x,192)*Get(x,196)*2);
    table(216, Get(x,212)*88);
    for (U off : {172u,180u,192u,196u,204u,212u})
        Check(Get(x,off)==Get(y,off), "Studio table count changed");
    for (U i=0; i<Get(x,180); ++i)
    {
        const U a=Get(x,184)+i*80, b=Get(y,184)+i*80;
        Same(x,a,y,b,76);
        Same(x,Get(x,a+76),y,Get(y,b+76),Get(x,a+68)*Get(x,a+72)+768);
    }
    for (U i=0; i<Get(x,204); ++i)
    {
        const U a=Get(x,208)+i*76, b=Get(y,208)+i*76;
        Same(x,a,y,b,72);
        for (U j=0; j<Get(x,a+64); ++j)
        {
            const U u=Get(x,a+72)+j*112, v=Get(y,b+72)+j*112;
            Same(x,u,y,v,76);
            Same(x,u+104,y,v+104,8);
            for (U field : {80u,92u})
            {
                const U size=Get(x,u+field);
                Check(size==Get(y,v+field), "Vertex/normal count changed");
                Same(x,Get(x,u+field+4),y,Get(y,v+field+4),size);
                Same(x,Get(x,u+field+8),y,Get(y,v+field+8),size*12);
            }
            for (U k=0; k<Get(x,u+72); ++k)
            {
                const U m=Get(x,u+76)+k*20, n=Get(y,v+76)+k*20;
                Same(x,m,y,n,4);
                Same(x,m+8,y,n+8,12);
                const U start=Get(x,m+4);
                U p=start;
                while (const auto count=Get<std::int16_t>(x,p)) p+=2+8*std::abs(int(count));
                Same(x,start,y,Get(y,n+4),p+2-start);
            }
        }
    }
}

void Compare(View x, View y)
{
    const auto oldModel = PreparedSequenceModel::Read(x, policy);
    const auto newModel = PreparedSequenceModel::Read(y, policy);
    Check(oldModel.Tagged() && newModel.Tagged(), "Tag lost");
    SequenceSafetyView oldView, newView;
    Check(ReadSequenceSafety(x.first(oldModel.RetainedBytes()), oldView, policy) == SequenceSafetyStatus::Ready &&
          ReadSequenceSafety(y.first(newModel.RetainedBytes()), newView, policy) == SequenceSafetyStatus::Ready,
          "Resident prefix rejected");
    CompareGeometry(x,y);
    const U count = Get(x,164), bones = Get(x,140), sa = Get(x,168), sb = Get(y,168);
    Check(count == Get(y,164) && bones == Get(y,140) && y.size() < x.size(), "Unexpected model size");
    const U ra = Get(x,sa-12), rb = Get(y,sb-12);
    Same(x,0,y,0,72);
    Same(x,76,y,76,92);
    Same(x,Get(x,188),y,Get(y,188),x.size()-Get(x,188));
    Check(x.size()-Get(x,188) == y.size()-Get(y,188), "Pixel size changed");
    for (U i = 0; i < count; ++i)
    {
        ++sequences;
        const U a = ra + i*32, b = rb + i*32;
        Same(x,a+8,y,b+8,24);
        const U ax = Get(x,a), by = Get(y,b), frames = Get(x,a+8), blends = Get(x,a+12);
        const U sizeX = Get(x,a+4), sizeY = Get(y,b+4);
        const U da = sa + i*176, db = sb + i*176;
        Same(x,da,y,db,52);
        Same(x,da+56,y,db+56,8);
        Same(x,da+68,y,db+68,56);
        Same(x,da+128,y,db+128,48);
        Same(x,Get(x,da+52),y,Get(y,db+52),Get(x,da+48)*76);
        Same(x,Get(x,da+64),y,Get(y,db+64),Get(x,da+60)*20);
        const bool ready = Get(x,a+24) != 0;
        for (const float f : {0.f, float(frames-1), float(frames), -1.f})
        {
            const auto expect = !ready ? SequenceCheck::InvalidTrack :
                (f<0 || f>=frames ? SequenceCheck::InvalidFrame : SequenceCheck::Ready);
            Check(oldView.Check({ax,frames,blends,0,bones},f) == expect &&
                  newView.Check({by,frames,blends,0,bones},f) == expect, "Sampler policy changed");
        }
        if (!ready)
        {
            ++blocked;
            Check(sizeX == sizeY, "Quarantine extent changed");
            Same(x,ax,y,by,sizeX);
            continue;
        }
        auto src = x.subspan(ax,sizeX), dst = y.subspan(by,sizeY);
        for (U base = 0; base < bones*blends*12; base+=12)
            for (U axis=0; axis<6; ++axis)
            {
                ++channels;
                samples += frames;
                U u = Get<std::uint16_t>(src,base+2*axis), v = Get<std::uint16_t>(dst,base+2*axis);
                Check(bool(u) == bool(v), "Channel presence changed");
                if (!u) continue;
                u+=base;
                v+=base;
                U consumed=0;
                do {
                    const U used=Get<std::uint8_t>(src,u), run=Get<std::uint8_t>(src,u+1);
                    Check(used && run>=used, "Invalid reference channel");
                    const U step=2*(1+used);
                    Same(src,u,dst,v,step+4);
                    consumed+=run;
                    u+=step;
                    v+=step;
                } while (consumed < frames);
            }
    }
}

void NegativeChecks(const Data& original)
{
    // A live reference embedded in the apparently unused region must veto
    // compaction, even for models that pass the normal animation-only checks.
    auto reject = [&](U field, U value) {
        auto bad = original;
        std::memcpy(bad.data()+field, &value, 4);
        try { character_compact::Compact(bad,policy); }
        catch (const std::runtime_error&) { ++malformed; return; }
        throw std::runtime_error("Accepted an unsupported layout");
    };
    const U dead = Get(original,160) + 32 * Get(original,156) + 16;
    const U desc = Get(original,168);
    const U body = Get(original,208);
    const U model = Get(original,body+72);
    Check(Get(original,model+80)>0, "Expected non-empty reference mesh");
    reject(model+88,dead);
    reject(desc+88,4);
    reject(220,8);
    reject(Get(original,176)+100,4);
    reject(Get(original,200),0xffff);
    reject(desc-12,244);
    reject(188,desc);
    reject(72,0xffff);
    reject(196,0xffffffff);
    reject(desc+124,dead);
    for (U i=0; i<Get(original,164); ++i)
    {
        if (Get(original,desc+176*i+48) == 0) continue;
        const U eventField = desc+176*i+52;
        reject(eventField,Get(original,desc+124)+12);
        // A legitimate early event moves the beginning of the kept region.
        auto eventModel = original;
        std::memcpy(eventModel.data()+eventField,&dead,4);
        const auto retained = character_compact::Compact(eventModel,policy);
        const U newField = Get(retained,168)+176*i+52;
        Same(original,dead,retained,Get(retained,newField),Get(original,eventField-4)*76);
        return;
    }
    throw std::runtime_error("Expected an event-bearing reference");
}
}

int wmain(int argc, wchar_t** argv)
{
    try
    {
        Check(argc == 3, "Usage: check OLD_PLAYER_FOLDER NEW_PLAYER_FOLDER");
        const auto before = std::filesystem::path(argv[1]);
        const auto after = std::filesystem::path(argv[2]);
        unsigned count=0;
        for (const auto& dir : std::filesystem::directory_iterator(before))
        {
            const auto name=dir.path().filename();
            const auto word=name.string();
            if (!dir.is_directory() || !word.starts_with("csol") || word.size()==4 ||
                word.find_first_not_of("0123456789",4)!=std::string::npos) continue;
            const auto relative=name / (word+".mdl");
            const auto x=File(before/relative), y=File(after/relative);
            Compare(x,y);
            if(word=="csol1") NegativeChecks(x);
            ++count;
        }
        Check(count && malformed==11, "Missing reference inputs");
        std::cout << "files=" << count << " sequences=" << sequences << " protected=" << blocked
                  << " channels=" << channels << " samples=" << samples << " rejected=" << malformed << '\n';
        return 0;
    }
    catch(const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
}
