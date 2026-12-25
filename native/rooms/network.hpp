// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <winsock2.h>
#include <ws2tcpip.h>
#include <mstcpip.h>
#include <mswsock.h>
#include <windows.h>
#include "lobby.hpp"
#include <filesystem>
#include <memory>
#include <stdexcept>
#include <system_error>
#include <utility>

namespace bing::rooms {
namespace fs=std::filesystem;
inline Tick Now() {return GetTickCount64();}
inline void Check(bool value,const char* what) { if (!value) throw std::runtime_error(what); }
struct Winsock {
    WSADATA data{};
    Winsock() {Check(WSAStartup(MAKEWORD(2,2),&data)==0,"Winsock startup");}
    ~Winsock() {WSACleanup();}
};
using Endpoint=sockaddr_in;
inline Endpoint Loop(unsigned port) {
    Endpoint e{};
    e.sin_family=AF_INET;
    e.sin_port=htons(static_cast<unsigned short>(port));
    e.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
    return e;
}
inline Endpoint Address(const char* ip,unsigned port) {
    auto e=Loop(port);
    Check(port && port<=65535 && InetPtonA(AF_INET,ip,&e.sin_addr)==1,"invalid endpoint");
    return e;
}
inline std::uint64_t Key(const Endpoint& e) {
    return (std::uint64_t(e.sin_addr.s_addr)<<16)|e.sin_port;
}
inline bool Utf8(std::string_view s) {
    return s.empty() || MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,s.data(),int(s.size()),nullptr,0)>0;
}
class Socket {
    SOCKET s_{INVALID_SOCKET};
public:
    Socket()=default;
    Socket(const Socket&)=delete;
    Socket& operator=(const Socket&)=delete;
    Socket(Socket&& old) noexcept:s_(std::exchange(old.s_,INVALID_SOCKET)){}
    Socket& operator=(Socket&& old) noexcept {std::swap(s_,old.s_);return *this;}
    ~Socket() {if (*this) closesocket(s_);}
    SOCKET Get() const {return s_;}
    explicit operator bool() const {return s_!=INVALID_SOCKET;}
    void Bind(const Endpoint& addr,bool many=false) {
        Check(!*this,"socket reuse");
        s_=socket(AF_INET,SOCK_DGRAM,IPPROTO_UDP);
        Check(bool(*this),"UDP socket");
        BOOL yes=TRUE,no=FALSE;
        DWORD n{};
        WSAIoctl(s_,SIO_UDP_CONNRESET,&no,sizeof(no),nullptr,0,&n,nullptr,nullptr);
        Check(setsockopt(s_,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<char*>(&yes),sizeof(yes))==0 &&
              bind(s_,reinterpret_cast<const sockaddr*>(&addr),sizeof(addr))==0,"UDP address unavailable");
        u_long mode=1;
        Check(ioctlsocket(s_,FIONBIO,&mode)==0,"nonblocking UDP");
        int size=many?2*1024*1024:256*1024;
        setsockopt(s_,SOL_SOCKET,SO_RCVBUF,reinterpret_cast<char*>(&size),sizeof(size));
    }
    void Connect(const Endpoint& remote) {
        Check(connect(s_,reinterpret_cast<const sockaddr*>(&remote),sizeof(remote))==0,"connect UDP");
    }
    unsigned Port() const {
        Endpoint addr{};
        int n=sizeof(addr);
        Check(getsockname(s_,reinterpret_cast<sockaddr*>(&addr),&n)==0,"get local UDP port");
        return ntohs(addr.sin_port);
    }
    bool Send(Bytes bytes,const Endpoint* dest=nullptr) const {
        auto* ptr=reinterpret_cast<const char*>(bytes.data());
        int n=int(bytes.size());
        return dest?sendto(s_,ptr,n,0,reinterpret_cast<const sockaddr*>(dest),sizeof(*dest))==n:send(s_,ptr,n,0)==n;
    }
    int Receive(std::span<Byte> data,Endpoint* source=nullptr) const {
        int n=sizeof(Endpoint);
        auto* dst=reinterpret_cast<char*>(data.data());
        return source?recvfrom(s_,dst,int(data.size()),0,reinterpret_cast<sockaddr*>(source),&n):recv(s_,dst,int(data.size()),0);
    }
};
inline bool Plain(const fs::path& p) {
    DWORD attrs=GetFileAttributesW(p.c_str());
    return attrs!=INVALID_FILE_ATTRIBUTES && !(attrs&FILE_ATTRIBUTE_REPARSE_POINT);
}
inline void MakeDirectory(const fs::path& p) {
    Check(Plain(p.parent_path()),"unsafe parent");
    fs::create_directory(p);
    Check(Plain(p)&&fs::is_directory(p),"unsafe directory");
}
inline bool SafeRead(const fs::path& p,std::span<Byte> data,DWORD& length) {
    HANDLE h=CreateFileW(p.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    BY_HANDLE_FILE_INFORMATION info{};
    const bool ok=GetFileInformationByHandle(h,&info) && info.nNumberOfLinks==1 &&
        !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
        !info.nFileSizeHigh && info.nFileSizeLow<=data.size() &&
        ReadFile(h,data.data(),info.nFileSizeLow,&length,nullptr) && length && length==info.nFileSizeLow;
    CloseHandle(h);
    return ok;
}
inline bool SaveNew(const fs::path& p,Bytes data) {
    HANDLE h=CreateFileW(p.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if (h==INVALID_HANDLE_VALUE) return false;
    DWORD n{};
    bool ok=WriteFile(h,data.data(),DWORD(data.size()),&n,nullptr) && n==data.size() && FlushFileBuffers(h);
    CloseHandle(h);
    return ok;
}
}
