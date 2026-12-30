// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/client/rooms/warehouse_mesh.hpp"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>
#include <iterator>

using namespace csol::client::roomsui::shop;

int main(int argc,char** argv) {
    Require(argc==2);
    std::ifstream file(argv[1],std::ios::binary|std::ios::ate);
    Require(file && file.tellg()>0 && file.tellg()<=4*1024*1024);
    std::vector<std::byte> payload(std::size_t(file.tellg()));
    file.seekg(0);
    Require(bool(file.read(reinterpret_cast<char*>(payload.data()),payload.size())));
    auto art=Decode(payload);
    auto& lib=art.library;
    Require(lib.frames.size()==596 && art.indices.size()==69003*3 && art.vertices.size()==67106*Stride &&
        art.mask.size()*8==art.width*art.height && lib.models[68].clip==1 && lib.models[1024].clip==2);
    unsigned meshes{};
    for (const Mesh& m:lib.models) if (m.count) {
        ++meshes;
        Require(m.base+m.vertices<=67106);
        for (unsigned i=m.first;i<m.first+m.count;++i)
            Require(art.indices[i]<m.vertices);
    }
    Require(meshes==66 && lib.models[907].base+lib.models[907].vertices==67106);
    for (unsigned i=896;i<=907;++i)
        Require(lib.models[i].slot==((i<=899 || i==906)?2u:1u));
    unsigned animated{};
    for (const auto& cycle:lib.cycles) {
        const auto& first=lib.frames[cycle.first];
        for (unsigned i=1;i<cycle.count;++i) {
            const auto& frame=lib.frames[cycle.first+i];
            if (frame!=first) ++animated;
        }
    }
    Require(animated>500);
    for (const auto& frame:lib.frames) for (unsigned row=0;row<Channels;row+=4) {
        const float norm=frame[row]*frame[row]+frame[row+1]*frame[row+1]+frame[row+2]*frame[row+2];
        Require(std::fabs(norm-1.f)<0.002f);
    }
    unsigned rejects{};
    auto reject=[&](Bytes bytes) {
        try { (void)Decode(bytes); }
        catch (const std::runtime_error&) { ++rejects;return; }
        throw std::runtime_error("invalid model accepted");
    };
    for (auto cut:{0u,7u,8u,55u,56u,999u,unsigned(payload.size()-1)}) reject(Bytes(payload).first(cut));
    for (unsigned at=0;at<56;++at) {
        payload[at]^=std::byte{0x80};
        reject(payload);
        payload[at]^=std::byte{0x80};
    }
    payload.back()=std::byte{};
    reject(payload);
    std::printf("66 models, %zu frames, %u animated, %zu triangles, %u malformed inputs rejected\n",
                lib.frames.size(),animated,art.indices.size()/3,rejects);
}
