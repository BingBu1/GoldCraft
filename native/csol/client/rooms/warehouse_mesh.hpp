// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <stdexcept>
#include <vector>
#include <windows.h>
#include <compressapi.h>

namespace csol::client::roomsui::shop {

using Bytes=std::span<const std::byte>;
constexpr unsigned DefaultPrimary=1024, Channels=33*12, Stride=12;
using Frame=std::array<float,Channels>;
struct Mesh {unsigned first{},count{},clip{},slot{},base{},vertices{};};
struct Cycle {unsigned first{},count{};};
struct Library {
    std::array<Mesh,DefaultPrimary+1> models{};
    std::array<Cycle,6> cycles{};
    std::vector<Frame> frames;
};

struct Media {
    Library library;
    std::array<float,122*4> tiles{};
    std::vector<std::uint8_t> vertices,mask;
    std::vector<std::uint16_t> indices;
    unsigned width{},height{};
    Bytes jpeg;
};

inline void Require(bool ok) {
    if (!ok) throw std::runtime_error("invalid shop model resource");
}

struct Reader {
    Bytes rest;
    Bytes Take(std::size_t count) {
        Require(count<=rest.size());
        auto result=rest.first(count);
        rest=rest.subspan(count);
        return result;
    }
    template<class T> T Next() {
        T value;
        std::memcpy(&value,Take(sizeof(T)).data(),sizeof(T));
        return value;
    }
};

struct Header {
    unsigned meshes,clips,tiles,vertices,indices,frames,width,height,raw,packed,jpeg,mask;
};
static_assert(sizeof(Header)==48 && sizeof(Mesh)==24 && sizeof(Cycle)==8);

inline void DecodeGeometry(Media& media,const Header& h,Bytes bytes) {
    auto& library=media.library;
    Reader raw{bytes};
    unsigned offset{},base{};
    std::array<unsigned,66> order{};
    for (unsigned i=0;i<h.meshes;++i) {
        const auto id=raw.Next<unsigned>();
        const auto model=raw.Next<Mesh>();
        Require(id<library.models.size() && !library.models[id].count && (i==0)==(id==0) &&
            model.first==offset && model.count && model.count%3==0 && model.count<=h.indices-offset &&
            model.base==base && model.vertices && model.vertices<=65536 && model.vertices<=h.vertices-base &&
            model.clip<h.clips && (id?(model.slot==1 || model.slot==2):model.slot==0));
        library.models[id]=model;
        order[i]=id;
        offset+=model.count;
        base+=model.vertices;
    }
    for (unsigned id=896;id<=907;++id)
        Require(library.models[id].slot==((id<=899 || id==906)?2u:1u));
    Require(offset==h.indices && base==h.vertices && library.models[DefaultPrimary].slot==1 &&
            library.models[16].slot==2 && library.models[68].slot==1);
    offset=0;
    for (auto& cycle:library.cycles) {
        cycle=raw.Next<Cycle>();
        Require(cycle.first==offset && cycle.count>=2 && cycle.count<=256 && cycle.count<=h.frames-offset);
        offset+=cycle.count;
    }
    Require(offset==h.frames);
    for (unsigned i=0;i<h.tiles;++i) {
        const auto rect=raw.Next<std::array<std::uint16_t,4>>();
        Require(rect[0]>=4 && rect[1]>=4 && rect[2] && rect[3] &&
                unsigned(rect[0]+rect[2]+4)<=h.width && unsigned(rect[1]+rect[3]+4)<=h.height);
        for (unsigned j=0;j<4;++j) media.tiles[4*i+j]=float(rect[j])/float(j%2?h.height:h.width);
    }

    // Inverse of preview.py. Wrap the integer differences before converting
    // coordinates. Never accumulate quantization error in floating point.
    library.frames.resize(h.frames);
    for (unsigned j=0;j<Channels;++j) {
        std::uint16_t value{};
        const float unit=j%4==3?1.f/512.f:1.f/32760.f;
        for (auto& frame:library.frames) {
            value=std::uint16_t(value+raw.Next<std::uint16_t>());
            frame[j]=float(std::bit_cast<std::int16_t>(value))*unit;
        }
    }
    const auto verts=raw.Take(h.vertices*Stride);
    media.vertices.resize(verts.size());
    for (unsigned column=0;column<Stride;++column) {
        auto data=verts.subspan(column*h.vertices,h.vertices);
        for (unsigned i=0;i<h.vertices;++i)
            media.vertices[i*Stride+column]=std::to_integer<std::uint8_t>(data[i]);
    }
    for (unsigned base=0;base<media.vertices.size();base+=Stride) {
        const auto* v=media.vertices.data()+base;
        Require((v[7]&0x7c)!=0x7c && (v[9]&0x7c)!=0x7c && v[10]<33 && v[11]<h.tiles);
    }
    const auto lo=raw.Take(h.indices),hi=raw.Take(h.indices);
    media.indices.resize(h.indices);
    std::uint16_t index{};
    for (auto id:order) {
        const auto& mesh=library.models[id];
        for (unsigned i=mesh.first;i<mesh.first+mesh.count;++i) {
            index=std::uint16_t(index+std::to_integer<unsigned>(lo[i])+(std::to_integer<unsigned>(hi[i])<<8));
            Require(index<mesh.vertices);
            media.indices[i]=index;
        }
    }
    media.mask.resize(h.mask);
    std::memcpy(media.mask.data(),raw.Take(h.mask).data(),h.mask);
    Require(raw.rest.empty());
}

inline Media Decode(Bytes source) {
    Reader input{source};
    Require(source.size()<=4*1024*1024 && !std::memcmp(input.Take(8).data(),"CSOWMD02",8));
    const Header h=input.Next<Header>();
    Require(h.meshes==66 && h.clips==6 && h.tiles==122 && h.vertices>0 && h.vertices<=98304 &&
            h.indices>0 && h.indices<=512*1024 && h.frames>0 && h.frames<=6*256 &&
            h.width && h.width<=4096 && !(h.width%8) && h.height && h.height<=4096 &&
            h.mask==h.width*h.height/8 && h.raw==28*h.meshes+8*h.clips+8*h.tiles+
            2*Channels*h.frames+Stride*h.vertices+2*h.indices+h.mask && h.packed && h.jpeg);
    const auto packed=input.Take(h.packed);
    Media result;
    result.jpeg=input.Take(h.jpeg);
    Require(input.rest.empty() && h.jpeg>=4 && result.jpeg[0]==std::byte{0xff} &&
            result.jpeg[1]==std::byte{0xd8} && result.jpeg[h.jpeg-2]==std::byte{0xff} &&
            result.jpeg.back()==std::byte{0xd9});
    result.width=h.width;
    result.height=h.height;
    std::vector<std::byte> raw(h.raw);
    DECOMPRESSOR_HANDLE handle{};
    Require(CreateDecompressor(COMPRESS_ALGORITHM_LZMS,nullptr,&handle)!=FALSE);
    SIZE_T written{};
    const auto success=Decompress(handle,const_cast<std::byte*>(packed.data()),packed.size(),
                                  raw.data(),raw.size(),&written);
    CloseDecompressor(handle);
    Require(success && written==h.raw);
    DecodeGeometry(result,h,raw);
    return result;
}

} // namespace csol::client::roomsui::shop
