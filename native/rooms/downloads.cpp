// SPDX-License-Identifier: GPL-3.0-or-later
#include "host.hpp"
#include <winhttp.h>
#include <openssl/evp.h>

namespace bing::rooms {
namespace {
namespace http=goldcraft::http;
struct Internet {
    HINTERNET h{};
    explicit Internet(HINTERNET handle):h(handle){}
    ~Internet(){if (h) WinHttpCloseHandle(h);}
    Internet(const Internet&)=delete;
};
std::wstring Target(const std::string& name) {
    constexpr wchar_t hex[]=L"0123456789ABCDEF";
    std::wstring path=L"/goldcraft/";
    path.reserve(path.size()+name.size()*3);
    for (unsigned char c:name) {
        if ((c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') ||
            c=='/' || c=='_' || c=='.' || c=='-') path+=wchar_t(c);
        else {path+=L'%';path+=hex[c>>4];path+=hex[c&15];}
    }
    return path;
}
http::Body LoadScope(const Settings& s) {
    // R13g precaches the source movie for the native downloader. Never
    // make other videos, settings or arbitrary filesystem paths public.
    constexpr char digest[]="d2981240a9f47429c631de6e3babb3f08370de4d7f3ff43438fe5c43b212b803";
    const auto file=s.Slot(0)/"cs/cstrike/sprites/sfscope.bik";
    constexpr unsigned size=1213228;
    auto bytes=std::make_shared<http::Bytes>(size);
    DWORD n{};
    if (!Plain(file.parent_path()) || !SafeRead(file,*bytes,n) || n!=size) return {};
    unsigned char hash[EVP_MAX_MD_SIZE]{};
    unsigned len{};
    if (EVP_Digest(bytes->data(),bytes->size(),hash,&len,EVP_sha256(),nullptr)!=1 || len!=32) return {};
    constexpr char hex[]="0123456789abcdef";
    for (unsigned i=0;i<len;++i)
        if (digest[2*i]!=hex[hash[i]>>4] || digest[2*i+1]!=hex[hash[i]&15]) return {};
    return bytes;
}
http::LookupResult FromServer(unsigned port,const std::wstring& path) {
    // No forwarding of arbitrary targets or headers. The game engine's
    // completed precache and resource-integrity checks remain authoritative.
    // One session per bounded HTTP worker instead of initializing WinHTTP
    // again for each of several thousand small files on a cold join.
    thread_local Internet session(WinHttpOpen(L"BingSangRooms/1",WINHTTP_ACCESS_TYPE_NO_PROXY,
        WINHTTP_NO_PROXY_NAME,WINHTTP_NO_PROXY_BYPASS,0));
    if (!session.h || !WinHttpSetTimeouts(session.h,500,500,1500,10000)) return http::LookupResult::busy();
    Internet server(WinHttpConnect(session.h,L"127.0.0.1",INTERNET_PORT(port),0));
    if (!server.h) return http::LookupResult::busy();
    Internet request(WinHttpOpenRequest(server.h,L"GET",path.c_str(),nullptr,WINHTTP_NO_REFERER,
        WINHTTP_DEFAULT_ACCEPT_TYPES,WINHTTP_FLAG_ESCAPE_DISABLE|WINHTTP_FLAG_REFRESH));
    DWORD disable=WINHTTP_DISABLE_REDIRECTS|WINHTTP_DISABLE_COOKIES|WINHTTP_DISABLE_AUTHENTICATION;
    if (!request.h || !WinHttpSetOption(request.h,WINHTTP_OPTION_DISABLE_FEATURE,&disable,sizeof(disable)) ||
        !WinHttpSendRequest(request.h,WINHTTP_NO_ADDITIONAL_HEADERS,0,WINHTTP_NO_REQUEST_DATA,0,0,0) ||
        !WinHttpReceiveResponse(request.h,nullptr)) return http::LookupResult::busy();
    auto number=[&](DWORD query,DWORD& value) {
        DWORD n=sizeof(value);
        return WinHttpQueryHeaders(request.h,query|WINHTTP_QUERY_FLAG_NUMBER,nullptr,&value,&n,nullptr)!=0;
    };
    DWORD code{},size{};
    if (!number(WINHTTP_QUERY_STATUS_CODE,code)) return http::LookupResult::busy();
    if (code==404) return {};
    if (code!=200 || !number(WINHTTP_QUERY_CONTENT_LENGTH,size) || !size || size>http::max_file_size)
        return http::LookupResult::busy();
    auto body=std::make_shared<http::Bytes>(size);
    DWORD total{};
    while (total<size) {
        DWORD read{};
        if (!WinHttpReadData(request.h,body->data()+total,size-total,&read) || !read || read>size-total)
            return http::LookupResult::busy();
        total+=read;
    }
    return http::LookupResult(body);
}
}
Downloads::Downloads(const Settings& s,const Slots& slots):settings_(s),slots_(slots) {
    Check(launcher_.configure(s.root/"cs"/"launcher-public"),"launcher root");
    scope_=LoadScope(s);
    Status(0,0);
    Check(server_.start(s.bind,std::uint16_t(s.tcp),[this](const std::string& name){
        try {return Request(name);} catch (...) {return http::LookupResult::busy();}
    },bool(scope_)),"HTTP port unavailable, stop the previous server first");
}
void Downloads::Status(int online,int rooms) {
    auto capacity=int((std::min)(settings_.capacity*MaxMembers,256u));
    launcher_.publish_status(true,"冰桑大灾变 · 房间大厅",std::to_string(rooms)+" 间房开放",online,capacity,settings_.address);
}
http::LookupResult Downloads::Request(const std::string& name) {
    if (http::launcher_name(name)) return launcher_.request(name);
    const bool scope=scope_ && name=="sprites/sfscope.bik";
    if (!scope && !http::resource_name(name)) return {};
    // Recheck the matching precached weapon descriptor through an active
    // worker. Its download switches remain authoritative even after startup.
    auto target=Target(scope?"sprites/weapon_sfsniper.txt":name);
    bool busy=false;
    for (unsigned i=0;i<settings_.capacity;++i) {
        if (slots_[i].state!=State::Running) continue;
        auto result=FromServer(settings_.httpBase+i,target);
        if (result.body && slots_[i].state==State::Running)
            return scope?http::LookupResult(scope_):result;
        busy|=result.status==http::LookupStatus::busy;
    }
    return busy?http::LookupResult::busy():http::LookupResult{};
}
}
