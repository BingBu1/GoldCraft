// SPDX-License-Identifier: GPL-3.0-or-later
#include "journal.hpp"
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <algorithm>
#include <span>

namespace csol::persistence {
namespace {
constexpr std::size_t FileBytes=128;
using Record=std::array<std::uint8_t,FileBytes>;
std::uint32_t Checksum(std::span<const std::uint8_t> bytes){
    std::uint32_t value=2166136261u;for(auto b:bytes)value=(value^b)*16777619u;return value;
}
void Word(Record& bytes,std::size_t at,std::uint64_t value,unsigned count){for(unsigned i=0;i<count;++i)bytes[at+i]=std::uint8_t(value>>(i*8));}
std::uint64_t Word(const Record& bytes,std::size_t at,unsigned count){std::uint64_t value{};for(unsigned i=0;i<count;++i)value|=std::uint64_t(bytes[at+i])<<(i*8);return value;}
Record Encode(const Request& request){
    Record bytes{};bytes[0]='C';bytes[1]='S';bytes[2]='O';bytes[3]='P';bytes[4]=1;bytes[5]=std::uint8_t(request.operation);
    std::copy(request.ledger.bytes.begin(),request.ledger.bytes.end(),bytes.begin()+8);
    std::copy(request.event.bytes.begin(),request.event.bytes.end(),bytes.begin()+24);
    std::copy(request.reference.bytes.begin(),request.reference.bytes.end(),bytes.begin()+40);
    Word(bytes,56,request.account,8);Word(bytes,64,std::uint64_t(request.amount),8);bytes[72]=std::uint8_t(request.asset.size());
    std::copy(request.asset.begin(),request.asset.end(),bytes.begin()+73);Word(bytes,124,Checksum(std::span(bytes).first(124)),4);return bytes;
}
bool Decode(const Record& bytes,Request& request){
    if(bytes[0]!='C'||bytes[1]!='S'||bytes[2]!='O'||bytes[3]!='P'||bytes[4]!=1||bytes[6]||bytes[7]||
        bytes[5]>std::uint8_t(Operation::RefundCoinDebit)||bytes[72]>48||Word(bytes,124,4)!=Checksum(std::span(bytes).first(124)))return false;
    for(std::size_t i=73+bytes[72];i<124;++i)if(bytes[i])return false;
    request={};request.operation=Operation(bytes[5]);
    std::copy_n(bytes.begin()+8,16,request.ledger.bytes.begin());std::copy_n(bytes.begin()+24,16,request.event.bytes.begin());
    std::copy_n(bytes.begin()+40,16,request.reference.bytes.begin());request.account=Word(bytes,56,8);
    const auto amount=Word(bytes,64,8);if(amount>std::uint64_t(MaximumBalance))return false;
    request.amount=std::int64_t(amount);request.asset.assign(reinterpret_cast<const char*>(bytes.data()+73),bytes[72]);
    return request.Valid()&&request.operation!=Operation::Snapshot;
}
bool Independent(HANDLE file){BY_HANDLE_FILE_INFORMATION info{};return GetFileInformationByHandle(file,&info)&&info.nNumberOfLinks==1&&!(info.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT);}
bool Read(const std::filesystem::path& path,Request& request){
    const auto file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;Record bytes{};DWORD read{};LARGE_INTEGER length{};
    const bool ok=Independent(file)&&GetFileSizeEx(file,&length)&&length.QuadPart==FileBytes&&ReadFile(file,bytes.data(),DWORD(bytes.size()),&read,nullptr)&&read==FileBytes;
    CloseHandle(file);return ok&&Decode(bytes,request);
}
bool NoReparse(const std::filesystem::path& path,bool allowMissing=false){
    for(auto part=path;!part.empty();){const DWORD attr=GetFileAttributesW(part.c_str());
        if(attr==INVALID_FILE_ATTRIBUTES){const auto error=GetLastError();if(!allowMissing||(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND))return false;}
        else if(attr&FILE_ATTRIBUTE_REPARSE_POINT)return false;
        auto parent=part.parent_path();if(parent==part)break;part=parent;}return true;
}
}
Journal::Journal(std::filesystem::path directory,EventId ledger):directory_(std::move(directory)),ledger_(ledger){}
Journal::~Journal(){if(lock_!=INVALID_HANDLE_VALUE)CloseHandle(lock_);}
bool Journal::Open(){
    if(!ledger_.Valid()||!directory_.is_absolute()||lock_!=INVALID_HANDLE_VALUE)return false;
    if(!NoReparse(directory_,true))return false;
    std::error_code error;std::filesystem::create_directories(directory_,error);
    if(error||!NoReparse(directory_))return false;
    lock_=CreateFileW((directory_/"owner.lock").c_str(),GENERIC_READ|GENERIC_WRITE,0,nullptr,OPEN_ALWAYS,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(lock_==INVALID_HANDLE_VALUE)return false;
    if(!Independent(lock_)){CloseHandle(lock_);lock_=INVALID_HANDLE_VALUE;return false;}return true;
}
bool Journal::Load(std::vector<Request>& output){
    if(lock_==INVALID_HANDLE_VALUE)return false;std::vector<Request> pending;std::error_code error;
    std::filesystem::directory_iterator it(directory_,error),end;if(error)return false;
    for(;it!=end;it.increment(error)){
        if(error)return false;const auto& path=it->path();if(path.extension()!=L".pending")continue;
        Request request;if(pending.size()>=10000||!Read(path,request)||request.ledger!=ledger_||path.stem().string()!=request.event.Text())return false;
        pending.push_back(std::move(request));
    }if(error)return false;output=std::move(pending);return true;
}
bool Journal::Put(const Request& request){
    if(lock_==INVALID_HANDLE_VALUE||!request.Valid()||request.operation==Operation::Snapshot||request.ledger!=ledger_)return false;
    const auto destination=directory_/(request.event.Text()+".pending");
    const DWORD attributes=GetFileAttributesW(destination.c_str());
    if(attributes!=INVALID_FILE_ATTRIBUTES){Request old;return Read(destination,old)&&request.SameMutation(old);}
    const auto temporary=directory_/(request.event.Text()+".writing");
    auto file=CreateFileW(temporary.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL|FILE_FLAG_WRITE_THROUGH,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    const auto bytes=Encode(request);DWORD written{};
    const bool ok=WriteFile(file,bytes.data(),DWORD(bytes.size()),&written,nullptr)&&written==bytes.size()&&FlushFileBuffers(file);
    CloseHandle(file);
    if(!ok){DeleteFileW(temporary.c_str());return false;}
    if(MoveFileExW(temporary.c_str(),destination.c_str(),MOVEFILE_WRITE_THROUGH))return true;
    Request existing;const bool same=Read(destination,existing)&&request.SameMutation(existing);DeleteFileW(temporary.c_str());return same;
}
bool Journal::Erase(const EventId& event){
    if(lock_==INVALID_HANDLE_VALUE||!event.Valid())return false;
    const auto path=directory_/(event.Text()+".pending");Request record;
    if(GetFileAttributesW(path.c_str())==INVALID_FILE_ATTRIBUTES)return GetLastError()==ERROR_FILE_NOT_FOUND;
    return Read(path,record)&&record.ledger==ledger_&&DeleteFileW(path.c_str());
}
}
