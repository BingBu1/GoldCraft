// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "assets.hpp"
#include <cmath>
#include <compressapi.h>
#include <stdexcept>

namespace csol::client::source_mesh
{
using Bytes = std::span<const std::byte>;
inline void Check(bool ok)
{
    if (!ok) throw std::runtime_error("invalid Source mesh data");
}
inline bool Tagged(Bytes bytes)
{
    return bytes.size() >= 8 && (!std::memcmp(bytes.data(), "GCSMESH1", 8) ||
        !std::memcmp(bytes.data(), "GCSVMDL1", 8) || !std::memcmp(bytes.data(), "GCSVMDL2", 8) ||
        !std::memcmp(bytes.data(), "GCSMESH2", 8) || !std::memcmp(bytes.data(), "GCSMESH3", 8) ||
        !std::memcmp(bytes.data(), "GCSVMDL3", 8));
}

// VTX is packed on byte boundaries. Use copies for unaligned fields.
struct Reader
{
    Bytes data;
    Bytes Take(size_t count)
    {
        Check(count <= data.size());
        const auto part = data.first(count);
        data = data.subspan(count);
        return part;
    }
    template<class T> T Read()
    {
        T result;
        std::memcpy(&result, Take(sizeof(T)).data(), sizeof(T));
        return result;
    }
    uint32_t Word() { return Read<uint32_t>(); }
    Reader At(size_t offset) const
    {
        Check(offset <= data.size());
        return {data.subspan(offset)};
    }
    uint32_t Field(size_t offset) const { return At(offset).Word(); }
    Reader Child(size_t offset) const
    {
        Check(Field(offset) == 1);
        return At(Field(offset + 4));
    }
};

struct Influence { float position[3], normal[3], joint, weight; };
struct BlendVertex { Influence extra[3]; };
struct Surface
{
    int texture;
    unsigned width, height;
    Bytes pixels;
    bool compressed;
    bool normalMap{};
    unsigned expanded{};
    float fps{};
    enum class Map { Base, Exponent, LightWarp } map{};

    void Upload(std::vector<GLuint>& frames) const
    {
        std::vector<std::byte> storage;
        Bytes data = pixels;
        if (expanded && expanded != pixels.size())
        {
            storage.resize(expanded);
            DECOMPRESSOR_HANDLE handle{};
            Check(CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &handle) != FALSE);
            SIZE_T written{};
            const auto ok = Decompress(handle, const_cast<std::byte*>(pixels.data()), pixels.size(),
                storage.data(), storage.size(), &written);
            CloseDecompressor(handle);
            Check(ok && written == expanded);
            data = storage;
        }
        if (!compressed)
        {
            Check(data.size() == 3*width*height);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D,0,GL_RGB8,width,height,0,GL_RGB,GL_UNSIGNED_BYTE,data.data());
            glGenerateMipmap(GL_TEXTURE_2D);
            return;
        }
        Reader file{data};
        Check(GLEW_EXT_texture_compression_s3tc && file.Field(0) == 0x00465456 &&
            file.Field(4) == 7 && file.Field(8) >= 2 && file.At(63).Read<uint16_t>() == 1 &&
            !(file.Field(20) & 0x4000));
        const unsigned w0 = file.Field(16) & 65535, h0 = file.Field(16) >> 16;
        Check(w0 && h0 && w0 <= 8192 && h0 <= 8192 && w0*h0 <= 16777216);
        Check(normalMap || (width == w0 && height == h0));
        const auto count = file.At(24).Read<uint16_t>();
        Check(count == 1 || (count > 1 && count <= 512 && fps > 0 && !normalMap));
        const auto format = file.Field(52);
        Check(format >= 13 && format <= 15);
        const auto levels = file.At(56).Read<uint8_t>();
        Check(levels && levels <= 14 && (std::max(w0,h0) >> (levels-1)));
        unsigned offset = file.Field(12);
        Check(offset >= 80 && offset <= data.size());
        if (file.Field(8) == 2)
        {
            const auto w = file.At(61).Read<uint8_t>(), h = file.At(62).Read<uint8_t>();
            if (w && h)
            {
                Check(file.Field(57) == 13);
                offset += ((w+3)/4)*((h+3)/4)*8;
            }
        }
        else
        {
            const auto entries = file.Field(68);
            Check(entries <= 32 && offset >= 80 + entries*8);
            offset = 0;
            for (unsigned i = 0; i < entries; ++i)
                if (file.Field(80+i*8)==0x30) offset = file.Field(84+i*8);
            Check(offset >= file.Field(12));
        }
        auto blocks = file.At(offset);
        const GLenum types[] = {GL_COMPRESSED_RGBA_S3TC_DXT1_EXT, GL_COMPRESSED_RGBA_S3TC_DXT3_EXT,
                                GL_COMPRESSED_RGBA_S3TC_DXT5_EXT};
        std::array<Bytes,14> layers;
        std::array<unsigned,14> sizes;
        for (int i = levels-1; i >= 0; --i)
        {
            const auto w = std::max(1u,w0>>i), h = std::max(1u,h0>>i);
            sizes[i] = ((w+3)/4)*((h+3)/4)*(format==13 ? 8 : 16);
            Check(sizes[i] <= blocks.data.size()/count);
            layers[i] = blocks.Take(sizes[i]*count);
        }
        // VTF stores all frames for a mip together, smallest mip first.
        if (count > 1)
        {
            frames.resize(count);
            glGenTextures(count, frames.data());
        }
        for (unsigned frame = 0; frame < count; ++frame)
        {
            if (!frames.empty()) glBindTexture(GL_TEXTURE_2D, frames[frame]);
            for (unsigned i = 0; i < levels; ++i)
                glCompressedTexImage2D(GL_TEXTURE_2D,i,types[format-13],
                    std::max(1u,w0>>i),std::max(1u,h0>>i),0,sizes[i],
                    layers[i].data()+frame*sizes[i]);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAX_LEVEL,levels-1);
            glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR_MIPMAP_LINEAR);
            if (file.Field(20)&4) glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_CLAMP_TO_EDGE);
            if (file.Field(20)&8) glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_CLAMP_TO_EDGE);
        }
    }
};

inline void Validate(const float (&v)[3])
{
    for (float value : v) Check(std::abs(value) < 1e6f);
}

struct Mesh
{
    int group{}, originalGroups{};
    std::vector<Vertex> vertices;
    std::vector<BlendVertex> blend;
    std::vector<uint32_t> indices;
    std::vector<Batch> batches;
    std::vector<Surface> surfaces;

    bool lightingFormat{};
    size_t textureBudget = 256u << 20;

    void ReadMaterial(Reader& input, Material& material, int index, unsigned width, unsigned height)
    {
        const auto w = input.Word(), h = input.Word(), flags = input.Word();
        const auto fps = input.Read<float>();
        Check(w && h && w <= 8192 && h <= 8192 && w*h <= 16777216 && flags < (lightingFormat ? 256 : 128) &&
              fps >= 0 && fps <= 480 && (!width || (width == w && height == h)));
        material.sourceTint = input.Read<std::array<float,3>>();
        for (float channel : material.sourceTint) Check(channel >= 0 && channel <= 16);
        material.sourceFlags = flags;
        material.sourceRate = fps;
        material.flags = (flags & 1 ? 4 : 0) | (flags & 16 ? 64 : 0);
        material.special = (flags & 6) != 0;
        material.depth = !material.special;
        material.cull = !(flags & 8);
        if (flags & 4) material.blend = flags & 2 ? Blend::AddAlpha : Blend::Add;
        else if (flags & 2) material.blend = Blend::Alpha;
        for (unsigned i = 0; i < 2; ++i)
        {
            const auto raw = input.Word(), size = input.Word();
            if (i && !raw && !size) break;
            Check(size && size <= raw && raw <= (128u << 20) && raw <= textureBudget);
            textureBudget -= raw;
            const bool vtf = i || (flags & 64);
            Check(vtf || raw == w*h*3);
            surfaces.push_back({index, w, h, input.Take(size), vtf, i != 0, raw, fps});
        }
        if (!(flags & 128)) return;
        auto& light = material.sourceLight;
        const auto parameters = input.Read<std::array<float,20>>();
        std::copy(parameters.begin(), parameters.end(), light.begin());
        Check(light[11] >= 0 && light[11] <= 255 && light[11] == std::floor(light[11]));
        if (int(light[11]) & 128)
        {
            const auto curve = input.Read<std::array<float,3>>();
            std::copy(curve.begin(), curve.end(), light.begin() + 20);
        }
        for (float value : material.sourceLight) Check(value >= 0 && value <= 1024);
        for (auto kind : {Surface::Map::Exponent, Surface::Map::LightWarp})
        {
            const auto width = input.Word(), height = input.Word();
            if (!width && !height) continue;
            Check(width && height && width <= 8192 && height <= 8192 && width*height <= 16777216);
            const auto bytes = width * height * 3;
            Check(bytes <= textureBudget);
            textureBudget -= bytes;
            surfaces.push_back({index, width, height, input.Take(bytes), false, false, 0, 0, kind});
        }
    }

    void Direct(Reader& input, unsigned count, unsigned elements, int bones, bool flip)
    {
        const auto joint = input.Word();
        const auto mdlSize = input.Word(), vvdSize = input.Word(), vtxSize = input.Word();
        const auto pose = input.Read<std::array<float, 12>>();
        const auto normal = input.Read<std::array<float, 9>>();
        Reader mdl{input.Take(mdlSize)}, vvd{input.Take(vvdSize)}, vtx{input.Take(vtxSize)};
        Check(joint < unsigned(bones));
        auto points = Points(mdl, vvd, vtx, count);
        const auto body = mdl.Child(232);
        Check(body.Field(4) == 1);
        const auto model = body.At(body.Field(12));
        const auto mesh = model.Child(72);
        Check(model.Field(80) == count && !model.Field(84) && mesh.Field(8) == count && !mesh.Field(12));
        const auto base = unsigned(vertices.size());
        for (unsigned i = 0; i < count; ++i)
        {
            points.Take(16); // Rigid target owns all source influences.
            const auto point = points.Read<std::array<float, 8>>();
            Vertex v{};
            v.bone = v.normalBone = int(joint);
            for (int j = 0; j < 3; ++j)
            {
                v.position[j] = pose[4*j+3];
                for (int k = 0; k < 3; ++k)
                {
                    v.position[j] += pose[4*j+k] * point[k];
                    v.normal[j] += normal[3*j+k] * point[3+k];
                }
            }
            v.uv[0] = point[6];
            v.uv[1] = point[7];
            vertices.push_back(v);
        }
        Triangles(vtx, base, count, elements, flip);
    }

    static Reader Points(Reader mdl, Reader vvd, Reader vtx, unsigned count)
    {
        Check(mdl.Field(0) == 0x54534449 && mdl.Field(4) >= 44 &&
            mdl.Field(4) <= 49 && vvd.Field(0) == 0x56534449 && vvd.Field(4) == 4 &&
            vtx.Field(0) == 7 && mdl.Field(8) == vvd.Field(8) && mdl.Field(8) == vtx.Field(16));
        Check(vvd.Field(16) == count && !vvd.Field(48));
        return vvd.At(vvd.Field(56));
    }

    void Triangles(Reader vtx, unsigned base, unsigned count, unsigned elements, bool flip)
    {
        AppendGroup(vtx.Child(28).Child(0).Child(0).Child(0).Child(0),base,count,elements,flip);
    }

    void AppendGroup(Reader strips, unsigned base, unsigned count, unsigned elements, bool flip)
    {
        Check(strips.Field(8) == elements && strips.Field(0) <= 65536);
        const auto remap = strips.At(strips.Field(4));
        auto list = strips.At(strips.Field(12));
        for (unsigned i = 0; i < elements; ++i)
        {
            const auto id = list.Read<uint16_t>();
            Check(id < strips.Field(0));
            const auto vertex = remap.At(9 * id + 4).Read<uint16_t>();
            Check(vertex < count);
            indices.push_back(base + vertex);
            if (flip && i % 3 == 2) std::swap(indices.back(), indices[indices.size()-3]);
        }
    }

    void Weighted(Reader& input, unsigned count, unsigned elements, int bones, unsigned lanes)
    {
        Check(lanes >= 1 && lanes <= 4);
        const auto base = unsigned(vertices.size());
        Reader uv{input.Take(count * 8)};
        if (lanes > 1) blend.resize(base + count);
        for (unsigned i = 0; i < count; ++i)
        {
            Vertex v{};
            v.uv[0] = uv.Read<float>();
            v.uv[1] = uv.Read<float>();
            float total = 0;
            for (unsigned k = 0; k < lanes; ++k)
            {
                const auto part = input.Read<Influence>();
                Validate(part.position);
                Validate(part.normal);
                Check(part.joint >= 0 && part.joint < bones && part.joint == std::floor(part.joint) &&
                    part.weight >= 0 && part.weight <= 1);
                total += part.weight;
                if (k == 0)
                {
                    std::memcpy(v.position, part.position, sizeof(v.position));
                    std::memcpy(v.normal, part.normal, sizeof(v.normal));
                    v.bone = v.normalBone = int(part.joint);
                }
                else if (part.weight > 0)
                {
                    // A negative normal index selects the blended vertex path.
                    v.normalBone = -1;
                    blend[base+i].extra[k-1] = part;
                }
            }
            Check(std::abs(total - 1) < 0.0001f);
            vertices.push_back(v);
        }
        for (unsigned i = 0; i < elements; ++i)
        {
            const auto vertex = input.Word();
            Check(vertex < count);
            indices.push_back(base + vertex);
        }
    }

    void ViewPart(Reader& input, Asset& asset, unsigned bones, bool multi)
    {
        const auto mdlSize = input.Word(), vvdSize = input.Word(), vtxSize = input.Word();
        const auto joints = input.Word(), count = input.Word(), field = input.Word();
        const auto meshes = multi ? field : 1u;
        unsigned width{}, height{}, vtf{}, normal{};
        if (!multi)
        {
            width = input.Word();
            height = input.Word();
            vtf = input.Word();
            normal = input.Word();
        }
        Check(joints && joints <= 255 && count && count <= 65536 && meshes && meshes <= 100);
        Reader mapping{input.Take(joints)};
        Reader mdl{input.Take(mdlSize)}, vvd{input.Take(vvdSize)}, vtx{input.Take(vtxSize)};
        Check(mdl.Field(4) == 49 && mdl.Field(156) == joints);
        const auto bind = mdl.At(mdl.Field(160));
        const auto base = unsigned(vertices.size());
        auto points = Points(mdl, vvd, vtx, count);
        const auto body = mdl.Child(232);
        Check(body.Field(4) == 1);
        const auto model = body.At(body.Field(12));
        Check(model.Field(72) == meshes && model.Field(80) == count && !model.Field(84));
        const auto lods = vtx.Child(28).Child(0);
        Check(lods.Field(0) > 0);
        const auto lod = lods.At(lods.Field(4));
        Check(lod.Field(0) == meshes);
        const auto first = int(asset.materials.size());
        asset.materials.resize(first + meshes);
        blend.resize(base + count);
        unsigned cursor = 0;
        for (unsigned m = 0; m < meshes; ++m)
        {
            const auto mesh = model.At(model.Field(76)).At(116*m);
            const auto n = mesh.Field(8);
            Check(n && mesh.Field(12) == cursor && n <= count-cursor);
            const int texture = first + int(m);
            const auto elements = multi ? input.Word() : field;
            Check(elements && elements % 3 == 0 && elements <= 3000000-indices.size());
            if (multi)
            {
                const size_t image = surfaces.size();
                ReadMaterial(input, asset.materials[texture], texture, 0, 0);
                width = surfaces[image].width;
                height = surfaces[image].height;
            }
            else
            {
                Check(width && height && width <= 8192 && height <= 8192 && width*height <= 16777216);
                surfaces.push_back({texture,width,height,input.Take(vtf ? vtf : 3*width*height),vtf != 0});
                if (normal) surfaces.push_back({texture,width,height,input.Take(normal),true,true});
            }
            const auto offset = unsigned(indices.size());
            const auto source = lod.At(lod.Field(4)).At(9*m);
            const auto groups = source.Field(0);
            Check(groups && groups <= 256);
            for (unsigned j = 0; j < groups; ++j)
            {
                const auto strips = source.At(source.Field(4)).At(j*25);
                const auto size = strips.Field(8);
                Check(size && size % 3 == 0 && size <= offset + elements - indices.size());
                AppendGroup(strips, base+cursor, n, size, false);
            }
            Check(indices.size() == offset+elements);
            batches.push_back({offset, elements, 0, 0, texture});
            ViewVertices(points, bind, mapping, n, bones, width, height);
            cursor += n;
        }
        Check(cursor == count);
    }

    void ViewVertices(Reader& points, Reader bind, Reader mapping, unsigned count, unsigned bones,
                      unsigned width, unsigned height)
    {
        const auto base = unsigned(vertices.size());
        for (unsigned i = 0; i < count; ++i)
        {
            const auto weights = points.Read<std::array<float,3>>();
            const auto ids = points.Read<std::array<uint8_t,3>>();
            const auto lanes = points.Read<uint8_t>();
            const auto point = points.Read<std::array<float,8>>();
            Check(lanes >= 1 && lanes <= 3);
            Vertex v{};
            v.uv[0] = point[6] * width;
            v.uv[1] = point[7] * height;
            Check(std::abs(v.uv[0]) < 1e10f && std::abs(v.uv[1]) < 1e10f);
            float total = 0;
            for (unsigned k = 0; k < lanes; ++k)
            {
                Check(ids[k] < mapping.data.size());
                const auto joint = mapping.At(ids[k]).Read<uint8_t>();
                Check(joint < bones && weights[k] >= 0 && weights[k] <= 1);
                total += weights[k];
                const auto matrix = bind.At(ids[k]*216 + 96).Read<Bones::value_type>();
                Influence part{};
                part.joint = float(joint);
                part.weight = weights[k];
                for (int row = 0; row < 3; ++row)
                {
                    part.position[row] = matrix[row][3];
                    for (int axis = 0; axis < 3; ++axis)
                    {
                        part.position[row] += matrix[row][axis] * point[axis];
                        part.normal[row] += matrix[row][axis] * point[axis+3];
                    }
                }
                Validate(part.position);
                Validate(part.normal);
                if (k == 0)
                {
                    std::memcpy(v.position, part.position, sizeof(v.position));
                    std::memcpy(v.normal, part.normal, sizeof(v.normal));
                    v.bone = joint;
                    v.normalBone = lanes == 1 ? joint : -1;
                }
                else blend[base+i].extra[k-1] = part;
            }
            Check(std::abs(total - 1.f) < .0001f);
            vertices.push_back(v);
        }
    }

    void ParseView(Reader& input, Asset& asset, bool multi)
    {
        auto rig = std::make_unique<SourceView>();
        const auto fov = input.Read<float>();
        const auto parts = input.Word(), bones = input.Word(), clips = input.Word(), idle = input.Word();
        const auto& header = asset.Header();
        Check(fov >= 10 && fov <= 150 && parts >= 1 && parts <= 2 && bones && bones <= MAXSTUDIOBONES &&
              clips && clips <= 256 && idle < unsigned(header.numseq) && header.numbodyparts > 0);
        rig->focal = (4.f/3.f) / std::tan(fov * .00872664626f);
        rig->idle = int(idle);
        for (unsigned i = 0; i < bones; ++i)
        {
            const auto parent = input.Read<int>();
            Check(parent >= -1 && parent < int(i));
            rig->parents.push_back(parent);
        }
        rig->sequences.resize(header.numseq);
        for (unsigned i = 0; i < clips; ++i)
        {
            const auto slot = input.Word(), frames = input.Word();
            const float fps = input.Read<float>();
            Check(slot < rig->sequences.size() && frames && frames <= 4096 && fps > 0 && fps <= 480);
            auto& clip = rig->sequences[slot];
            Check(clip.keys.empty());
            clip.frames = int(frames);
            clip.fps = fps;
            const auto raw = input.Take(frames * bones * sizeof(SourceView::Sample));
            clip.keys.resize(frames * bones);
            std::memcpy(clip.keys.data(), raw.data(), raw.size());
            for (const auto& key : clip.keys)
            {
                Validate(key.position);
                float length = 0;
                for (float q : key.rotation) length += q*q;
                Check(std::abs(length-1.f) < .001f);
            }
        }
        Check(!rig->sequences[idle].keys.empty());
        for (unsigned i = 0; i < parts; ++i) ViewPart(input, asset, bones, multi);
        Check(input.data.empty());
        asset.sourceView = std::move(rig);
        asset.handAdaptationChecked = true;
    }

    void Parse(Bytes data, Asset& asset)
    {
        Check(Tagged(data));
        Reader input{data.subspan(8)};
        lightingFormat = data[7] == std::byte{'3'};
        const bool multi = lightingFormat || data[7] == std::byte{'2'};
        if (!std::memcmp(data.data(), "GCSVMDL", 7))
        {
            Check(asset.name.starts_with("models/v_"));
            return ParseView(input, asset, multi);
        }
        const auto& h = asset.Header();
        group = input.Word();
        originalGroups = input.Word();
        const auto first = input.Word(), parts = input.Word();
        Check(group >= 0 && group < originalGroups && originalGroups <= h.numbodyparts &&
            parts && parts <= 100 && first < unsigned(h.numskinref) && parts <= h.numskinref - first);
        auto skin = asset.Data<int16_t>(h.skinindex, h.numskinref);
        for (unsigned i = 0; i < parts; ++i)
        {
            const auto w = input.Word(), height = input.Word(), count = input.Word(), elements = input.Word();
            const auto kind = input.Word(), size = input.Word(), vtf = multi ? 0u : input.Word();
            Check(w && height && w <= 8192 && height <= 8192 && w*height <= 16777216 &&
                count && count <= 500000 - vertices.size() && elements && elements % 3 == 0 &&
                elements <= 3000000 - indices.size());
            Reader payload{input.Take(size)};
            const auto start = unsigned(vertices.size());
            batches.push_back({unsigned(indices.size()), elements, group, 0, int(first + i)});
            if (kind == 1 || kind == 2)
                Direct(payload, count, elements, h.numbones, kind == 2);
            else
                Weighted(payload, count, elements, h.numbones, kind - 10);
            Check(payload.data.empty());
            for (size_t j = start; j < vertices.size(); ++j)
            {
                auto& v = vertices[j];
                Validate(v.position);
                Validate(v.normal);
                Check(std::abs(v.uv[0]) < 1e6f && std::abs(v.uv[1]) < 1e6f);
                v.uv[0] *= w;
                v.uv[1] *= height;
            }
            const int texture = skin[first+i];
            Check(texture >= 0 && size_t(texture) < asset.materials.size());
            if (multi) ReadMaterial(input, asset.materials[texture], texture, w, height);
            else surfaces.push_back({texture, w, height, input.Take(vtf ? vtf : 3*w*height), vtf != 0});
        }
        Check(input.data.empty());
    }
};
}
