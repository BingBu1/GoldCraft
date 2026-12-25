// SPDX-License-Identifier: GPL-3.0-or-later
#include "host.hpp"
#include "room_release_key.h"
#include <wincrypt.h>
#include <cstdio>
#include <openssl/evp.h>
#include <openssl/x509.h>
#include <rapidjson/document.h>
#ifdef GetObject
#undef GetObject
#endif
#include <set>

namespace bing::rooms {
namespace {
using Value=rapidjson::Value;
std::string Field(const Value& object,const char* name) {
    Check(object.IsObject() && object.HasMember(name) && object[name].IsString(),"invalid launcher document");
    const auto& entry=object[name];
    Check(entry.GetStringLength() && std::strlen(entry.GetString())==entry.GetStringLength(),"invalid signed field");
    return {entry.GetString(),entry.GetStringLength()};
}
std::vector<Byte> Decode64(const std::string& text) {
    DWORD n=DWORD(text.size());
    std::vector<Byte> bytes(n);
    DWORD flags=CRYPT_STRING_BASE64|CRYPT_STRING_STRICT;
    Check(CryptStringToBinaryA(text.c_str(),n,flags,bytes.data(),&n,nullptr,nullptr) && n,"invalid launcher encoding");
    bytes.resize(n);
    return bytes;
}
void CheckSignature(Bytes payload,Bytes signature) {
    const unsigned char* pos=RoomReleaseKey;
    std::unique_ptr<EVP_PKEY,decltype(&EVP_PKEY_free)> key(
        d2i_PUBKEY(nullptr,&pos,sizeof(RoomReleaseKey)),EVP_PKEY_free);
    std::unique_ptr<EVP_MD_CTX,decltype(&EVP_MD_CTX_free)> ctx(EVP_MD_CTX_new(),EVP_MD_CTX_free);
    Check(key && ctx && pos==RoomReleaseKey+sizeof(RoomReleaseKey) &&
        EVP_DigestVerifyInit(ctx.get(),nullptr,EVP_sha256(),nullptr,key.get())==1 &&
        EVP_DigestVerify(ctx.get(),signature.data(),signature.size(),payload.data(),payload.size())==1,
        "launcher signature verification failed");
}
bool Matches(Bytes bytes,std::string_view sha) {
    unsigned char digest[EVP_MAX_MD_SIZE]{};
    unsigned size{};
    if (sha.size()!=64 || EVP_Digest(bytes.data(),bytes.size(),digest,&size,EVP_sha256(),nullptr)!=1 || size!=32)
        return false;
    constexpr char hex[]="0123456789abcdef";
    for (unsigned i=0;i<size;++i)
        if (sha[2*i]!=hex[digest[i]>>4] || sha[2*i+1]!=hex[digest[i]&15]) return false;
    return true;
}
}
// Verify the bytes served by the existing launcher handler, once at startup.
// No player traffic or map changes can trigger disk checks here.
void CheckPublication(const fs::path& base) {
    goldcraft::http::LauncherFiles source;
    Check(source.configure(base),"invalid launcher directory");
    auto outer=source.request("launcher/v1/manifest.json");
    Check(bool(outer),"missing launcher manifest");
    rapidjson::Document doc;
    doc.Parse<rapidjson::kParseValidateEncodingFlag>(reinterpret_cast<const char*>(outer->data()),outer->size());
    Check(!doc.HasParseError() && doc.IsObject(),"invalid launcher envelope");
    const auto payload=Decode64(Field(doc,"payload"));
    CheckSignature(payload,Decode64(Field(doc,"signature")));
    doc.Parse<rapidjson::kParseValidateEncodingFlag>(reinterpret_cast<const char*>(payload.data()),payload.size());
    Check(!doc.HasParseError() && doc.IsObject() && doc.HasMember("schema") && doc["schema"].IsUint() &&
        doc["schema"].GetUint()==2 && doc.HasMember("files") && doc["files"].IsArray() &&
        doc["files"].Size()<=128 && doc.HasMember("plugins") && doc["plugins"].IsArray(),"unsupported launcher release");
    bool menu=false;
    for (const auto& name:doc["plugins"].GetArray())
        if (name.IsString() && std::string_view(name.GetString(),name.GetStringLength())=="CSOLSupport.dll") menu=true;
    std::set<std::string> names;
    for (const auto& item:doc["files"].GetArray()) {
        const auto path=Field(item,"path"),sha=Field(item,"sha256");
        Check(names.insert(path).second && item.HasMember("bytes") && item["bytes"].IsUint(),"invalid signed file");
        const auto data=source.request("launcher/v1/blobs/"+sha+"/"+path.substr(path.rfind('/')+1));
        Check(data && data->size()==item["bytes"].GetUint() && Matches(*data,sha),"launcher DLL missing or changed");
    }
    Check(menu && names.contains("cstrike/metahook/dlls/RoomLink.dll") &&
        names.contains("cstrike/metahook/plugins/CSOLSupport.dll"),"update the server to a signed room release first");
    std::printf("Launcher signature and %u core files verified.\n",unsigned(names.size()));
}
}
