// SPDX-License-Identifier: GPL-3.0-or-later
#include "host.hpp"
#include "../csol/scenario/core/classic_maps.hpp"
#include "../csol/scenario/core/map_support.hpp"
#include "../csol/scenario/core/classic_upgrades.hpp"
#include "../csol/scenario/core/map_catalog.hpp"
#include "../csol/scenario/core/classic_survival.hpp"
#include <rapidjson/document.h>
#ifdef GetObject
#undef GetObject
#endif
#include <fstream>
#include <set>
#include <iostream>

namespace bing::rooms {
namespace {
bool Directory(const fs::path& p) {
    if (!fs::is_directory(p)) return false;
    for (auto dir=p;!dir.empty();dir=dir.parent_path()) {
        if (!Plain(dir)) return false;
        if (dir==dir.root_path()) break;
    }
    return true;
}
std::string ReadFileBytes(const fs::path& file,std::size_t max) {
    Check(Plain(file) && fs::is_regular_file(file),"required file missing or unsafe");
    auto n=fs::file_size(file);
    Check(n && n<=max,"invalid settings or catalog size");
    std::string data(std::size_t(n),'\0');
    std::ifstream in(file,std::ios::binary);
    Check(in.read(data.data(),std::streamsize(n)) && in.peek()==EOF,"reading settings or catalog");
    return data;
}
struct Config {
    rapidjson::Document doc;
    explicit Config(const fs::path& path,bool optional=false) {
        if (optional && !fs::exists(path)) { doc.SetObject();return; }
        auto text=ReadFileBytes(path,1024*1024);
        auto pos=text.starts_with("\xef\xbb\xbf")?3:0;
        doc.Parse<rapidjson::kParseValidateEncodingFlag>(text.data()+pos,text.size()-pos);
        Check(!doc.HasParseError() && doc.IsObject(),"invalid JSON settings");
        std::set<std::string> keys;
        for (const auto& entry:doc.GetObject())
            Check(entry.name.GetStringLength()==std::strlen(entry.name.GetString()) &&
                keys.insert(entry.name.GetString()).second,"duplicate or invalid setting");
    }
    unsigned Number(const char* key,unsigned def,unsigned maximum=65535) const {
        if (!doc.HasMember(key)) return def;
        const auto& v=doc[key];
        Check(v.IsUint() && v.GetUint() && v.GetUint()<=maximum,"room capacity or port outside allowed range");
        return v.GetUint();
    }
    std::string String(const char* key,std::string def={}) const {
        if (!doc.HasMember(key)) return def;
        const auto& v=doc[key];
        Check(v.IsString() && v.GetStringLength()==std::strlen(v.GetString()) && v.GetStringLength()<256,"invalid text setting");
        return v.GetString();
    }
};
Grades Catalog(const fs::path& game,MapMask& classicMaps) {
    using namespace csol::scenario;
    MapCatalog catalog;
    ConfigError error;
    Check(Directory(game/"resource") && Directory(game/"maps"),"missing maps or resources");
    auto data=ReadFileBytes(game/"resource/maplist.csv",8*1024*1024);
    Check(ReadMapCatalog(data,catalog,error),"invalid scenario map catalog");
    AppendHostEventMaps(catalog);
    Grades grades{};
    classicMaps=0;
    const auto asset=[&](const char* name,std::uintmax_t size) {
        const auto path=game/name;
        return Plain(path) && fs::is_regular_file(path) && fs::file_size(path)==size;
    };
    const bool classicReady=Directory(game/"maps"/"classic") && Directory(game/"sound"/"zombi") &&
        Directory(game/"resource"/"csol"/"classic"/"v1") &&
        asset(classic::HudBackground,69404) && asset(classic::RecoveryTexture,65580) &&
        asset("sound/zombi/TD_Heal.wav",44981) && asset(classic::RecoverySound,36042);
    auto installed=[&](const char* name) {
        auto p=game/name;
        if (!Plain(p) || !fs::is_regular_file(p)) return false;
        auto size=fs::file_size(p);
        return size && size<=8*1024*1024 && size%8==0;
    };
    for (unsigned i=0;i<std::size(Maps);++i) {
        const auto& map=Maps[i];
        const auto* variant=FindSurvivalMapVariant(map.ticket);
        int id=variant?variant->mapId:map.ticket;
        const auto* row=catalog.Find(id);
        int limit=0;
        const auto file=game/"maps"/(std::string(map.bsp)+".bsp");
        if (row && row->fileName==map.bsp && catalog.DifficultyLimit(id,limit,error) &&
            limit>0 && limit<=7 && Plain(file) && fs::is_regular_file(file) && fs::file_size(file))
            grades[i]=Byte(limit);
        // Only the BSP and maplist entry are shared. A missing modern table
        // must not suppress a complete classic installation (or vice versa).
        if (classicReady && grades[i]) {
            const auto* original=FindClassicMap(map.ticket);
            if (original && HasMapGameplay(map.bsp,row->scenarioType) && ClassicFilesPresent(*original,installed))
                classicMaps|=MapMask{1}<<i;
        }
        if (grades[i] && id==TrapgateTicket) {
            const auto nav=game/"maps"/"zs_trapgate.nav";
            if (!Plain(nav) || !fs::is_regular_file(nav) || !fs::file_size(nav)) {
                grades[i]=0;
                classicMaps &= ~(MapMask{1}<<i);
            }
        }
        if (grades[i] && (FixedGrade(i) || id==117 || id==TrapgateTicket)) {
            const auto has=[&](const char* prefix,const char* stem) {
                return installed((std::string("maps/zbs_")+prefix+stem+".cso").c_str());
            };
            const auto* stem=variant?variant->Tables():map.bsp;
            const bool pursuit=row->scenarioType==1 || row->scenarioType==4;
            if (limit<int(FixedGrade(i)) || !HasMapGameplay(map.bsp,row->scenarioType) ||
                !has("",stem) || !has("wave_",variant?variant->Waves():stem) || !has("zt_",stem) ||
                (pursuit && (!has("trg_",map.bsp) || !has("sk_",map.bsp))) ||
                (row->scenarioType==4 && !has("rrr_",map.bsp)) ||
                (id==TrapgateTicket && (!has("sp_",map.bsp) || !has("difficulty_",map.bsp))) ||
                (id==117 && (!has("sp_",map.bsp) || !has("map_trg_",map.bsp)))) grades[i]=0;
        }
    }
    Check(std::any_of(grades.begin(),grades.end(),[](Byte b){return b>0;}),"no installed scenario maps");
    return grades;
}
bool Ignore(const fs::path& part) {
    for (const auto* x:{L"launcher-public",L"cstrike_downloads",L"logs",L"crashdumps",L"dumps",L"cache",
             L"steamapps",L"qconsole.log",L"console.log",L"debug.log",L"custom.hpk",L"errorlogs",L"downloads"})
        if (!_wcsicmp(part.filename().c_str(),x)) return true;
    auto ext=part.extension();
    for (const auto* x:{L".pdb",L".mdmp",L".dmp",L".log",L".dem",L".tmp",L".bak",L".part"})
        if (!_wcsicmp(ext.c_str(),x)) return true;
    return false;
}
// File metadata is available from the directory walk. Only the destination
// needs an open handle to reject multi-link files. Do not hard-link even
// immutable assets here: server updates own and replace the template.
struct Find {
    HANDLE handle{INVALID_HANDLE_VALUE};
    ~Find(){ if (handle!=INVALID_HANDLE_VALUE) FindClose(handle); }
};
template<class Callback>
void Walk(const fs::path& base,const fs::path& rel,Callback& visit) {
    const auto dir=rel.empty()?base:base/rel;
    Check(Plain(dir),"unsafe worker tree");
    WIN32_FIND_DATAW entry;
    Find find{FindFirstFileExW((dir/L"*").c_str(),FindExInfoBasic,&entry,FindExSearchNameMatch,nullptr,FIND_FIRST_EX_LARGE_FETCH)};
    if (find.handle==INVALID_HANDLE_VALUE) {
        Check(GetLastError()==ERROR_FILE_NOT_FOUND,"cannot inspect server directory");
        return;
    }
    do {
        if (!wcscmp(entry.cFileName,L".") || !wcscmp(entry.cFileName,L"..")) continue;
        Check(!(entry.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DEVICE)),
            "redirected or unsupported server entry");
        const auto name=rel/entry.cFileName;
        const bool directory=(entry.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY)!=0;
        if (visit(name,entry,directory) && directory) Walk(base,name,visit);
    } while (FindNextFileW(find.handle,&entry));
    Check(GetLastError()==ERROR_NO_MORE_FILES,"incomplete room directory scan");
}
void CheckPrivateFile(const fs::path& dst) {
    HANDLE file=CreateFileW(dst.c_str(),FILE_READ_ATTRIBUTES,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
        nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    bool ok=file!=INVALID_HANDLE_VALUE && GetFileInformationByHandle(file,&info) &&
        !(info.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
        info.nNumberOfLinks==1;
    if (file!=INVALID_HANDLE_VALUE) CloseHandle(file);
    Check(ok,"shared or redirected worker file");
}
void CopyPrivate(const fs::path& src,const fs::path& dst) {
    auto temp=dst;
    temp+=L".new-room-copy";
    Check(Plain(src) && Plain(dst.parent_path()) && CopyFileW(src.c_str(),temp.c_str(),TRUE),
        "room copy failed, check disk space or a previous partial copy");
    try {
        Check(Plain(temp) && fs::file_size(temp)==fs::file_size(src),"incomplete room copy");
        auto flags=GetFileAttributesW(temp.c_str());
        if (flags&FILE_ATTRIBUTE_READONLY)
            Check(SetFileAttributesW(temp.c_str(),flags&~FILE_ATTRIBUTE_READONLY)!=0,"room file permissions");
        Check(MoveFileExW(temp.c_str(),dst.c_str(),MOVEFILE_REPLACE_EXISTING)!=0,"room file locked, stop the previous process");
    } catch (...) {
        DeleteFileW(temp.c_str());
        throw;
    }
}
bool JournalOrLog(const fs::path& rel) {
    const auto& name=rel.native();
    return name.starts_with(L"cstrike\\csol\\scenario\\outbox\\") ||
        name.starts_with(L"csol\\scenario\\outbox\\") ||
        name.starts_with(L"cstrike\\addons\\amxmodx\\logs\\") ||
        name.starts_with(L"cstrike\\logs\\") || !_wcsicmp(rel.extension().c_str(),L".log") ||
        !_wcsicmp(rel.extension().c_str(),L".dmp") || !_wcsicmp(rel.extension().c_str(),L".mdmp");
}
void Archive(const fs::path& slot,const fs::path& rel) {
    // Keep the last obsolete version outside both the game search path
    // and the download service. Never touch the independent PG queue.
    auto backup=slot/L"previous";
    MakeDirectory(backup);
    for (auto& part:rel.parent_path()) {
        backup/=part;
        MakeDirectory(backup);
    }
    backup/=rel.filename();
    if (fs::exists(backup)) CheckPrivateFile(backup);
    Check(MoveFileExW((slot/L"cs"/rel).c_str(),backup.c_str(),MOVEFILE_REPLACE_EXISTING)!=0,
        "could not archive an obsolete worker file");
}
bool Writeable(const fs::path& rel) {
    const auto ext=rel.extension();
    for (auto x:{L".cfg",L".ini",L".json",L".vdf",L".dat",L".db",L".vault",L".txt",L".lst",L".hpk"})
        if (!_wcsicmp(ext.c_str(),x)) return true;
    return false;
}
void CheckPorts(const Settings& s) {
    auto available=[](const Endpoint& where,int type) {
        SOCKET sock=socket(AF_INET,type,0);
        BOOL yes=TRUE;
        const bool ok=sock!=INVALID_SOCKET &&
            setsockopt(sock,SOL_SOCKET,SO_EXCLUSIVEADDRUSE,reinterpret_cast<char*>(&yes),sizeof(yes))==0 &&
            bind(sock,reinterpret_cast<const sockaddr*>(&where),sizeof(where))==0;
        if (sock!=INVALID_SOCKET) closesocket(sock);
        if (!ok) throw std::runtime_error(std::string(type==SOCK_STREAM?"TCP ":"UDP ")+
            std::to_string(ntohs(where.sin_port))+" unavailable, stop the conflicting service first");
    };
    available(Address(s.bind.c_str(),s.port),SOCK_DGRAM);
    available(Address(s.bind.c_str(),s.tcp),SOCK_STREAM);
    for (unsigned i=0;i<s.capacity;++i) {
        available(Loop(s.gameBase+i),SOCK_DGRAM);
        available(Loop(s.steamBase+i),SOCK_DGRAM);
        available(Loop(s.httpBase+i),SOCK_STREAM);
    }
}
}
Settings Settings::Load(fs::path root,bool localTest) {
    Check(root.is_absolute() && root==root.lexically_normal() && root!=root.root_path() && Directory(root) &&
        Directory(root/"cs"/"cstrike") && Directory(root/"cs"/"launcher-public"),"use the server directory with cs and server-settings.json");
    Settings s;
    s.root=root;
    s.storage=root/".bingsang-rooms";
    const Config main(root/"server-settings.json"),rooms(root/"rooms.json",true);
    s.localTest=localTest;
    s.bind=main.String("bindAddress","0.0.0.0");
    s.port=main.Number("csPort",27015);
    s.tcp=main.Number("httpPort",27080);
    s.address=main.String("launcherGameAddress");
    s.publicUrl=main.String("httpPublicUrl");
    if (main.doc.HasMember("httpDownload"))
        Check(main.doc["httpDownload"].IsBool() && main.doc["httpDownload"].GetBool(),
            "room launcher needs the existing HTTP download service enabled");
    Check(s.publicUrl.empty() || goldcraft::http::public_url(s.publicUrl),"invalid httpPublicUrl");
    auto bound=Address(s.bind.c_str(),s.port);
    Check(!localTest || (bound.sin_addr.s_addr==htonl(INADDR_LOOPBACK) && s.publicUrl.starts_with("http://127.0.0.1:")),
        "test servers require loopback settings");
    s.capacity=rooms.Number("rooms",2,MaxRooms);
    s.gameBase=rooms.Number("gameBase",s.gameBase);
    s.steamBase=rooms.Number("steamBase",main.Number("steamPort",s.steamBase));
    s.httpBase=rooms.Number("httpBase",s.httpBase);
    std::set<unsigned> udp{s.port},tcp{s.tcp};
    for (unsigned i=0;i<s.capacity;++i) {
        Check(s.gameBase+i<=65535 && s.steamBase+i<=65535 && s.httpBase+i<=65535 &&
            udp.insert(s.gameBase+i).second && udp.insert(s.steamBase+i).second &&
            tcp.insert(s.httpBase+i).second,"overlapping room ports");
    }
    const auto base=root/"cs";
    for (const auto* path:{"hlds.exe","swds.dll","filesystem_stdio.dll","cstrike/dlls/mp.dll","launcher-public/manifest.json"})
        Check(Directory((base/path).parent_path()) && Plain(base/path) && fs::is_regular_file(base/path) &&
            fs::file_size(base/path),"missing server runtime or signed launcher manifest");
    CheckPublication(base/"launcher-public");
    if (s.publicUrl.empty()) std::puts("Warning: no httpPublicUrl. Set the public FastDL URL for tunnel clients.");
    s.grades=Catalog(root/"cs"/"cstrike",s.classicMaps);
    CheckPorts(s);
    return s;
}

void Settings::ResetSlot(unsigned i,bool initial) const {
    const auto start=Now();
    const auto slot=Slot(i),game=slot/L"cs";
    Check(Directory(game),"invalid worker root");
    std::vector<bool> keep(files.size(),false);
    std::vector<fs::path> obsolete;
    auto check=[&](const fs::path& rel,const WIN32_FIND_DATAW& item,bool directory) {
        if (directory) return true;
        auto found=byName.find(rel.native());
        if (found==byName.end()) {
            if (!JournalOrLog(rel)) {
                CheckPrivateFile(game/rel);
                obsolete.push_back(rel);
            }
            return false;
        }
        const auto index=found->second;
        const auto& meta=files[index];
        if (initial || meta.writeable) CheckPrivateFile(game/rel);
        keep[index]=meta.high==item.nFileSizeHigh && meta.low==item.nFileSizeLow &&
            !CompareFileTime(&meta.modified,&item.ftLastWriteTime);
        if (!initial && !keep[index] && !meta.writeable) CheckPrivateFile(game/rel);
        return false;
    };
    Walk(game,{},check);
    const auto examined=Now();
    for (const auto& rel:obsolete) Archive(slot,rel);
    for (const auto& rel:directories) {
        const auto dir=game/rel;
        if (!Plain(dir)) MakeDirectory(dir);
    }
    unsigned copies=0;
    for (std::size_t n=0;n<files.size();++n) if (!keep[n]) {
        const auto& meta=files[n];
        const auto src=meta.overlay.empty()?root/L"cs"/meta.name:meta.overlay;
        WIN32_FILE_ATTRIBUTE_DATA current{};
        Check(GetFileAttributesExW(src.c_str(),GetFileExInfoStandard,&current) &&
            current.nFileSizeHigh==meta.high && current.nFileSizeLow==meta.low &&
            !CompareFileTime(&meta.modified,&current.ftLastWriteTime),
            "server template changed while running, restart the lobby");
        CopyPrivate(src,game/meta.name);
        ++copies;
    }
    std::printf("Slot %u checked in %llu ms, %u copies, %u stale entries archived in %llu ms.\n",
        i+1,examined-start,copies,unsigned(obsolete.size()),Now()-examined);
}
void Settings::PrepareSourceModels() {
    const auto input=root/"SourceModels";
    if (!fs::exists(input)) return;
    Check(Directory(input),"invalid SourceModels directory");
    const auto tools=root/"ModelTools";
    const auto exe=tools/"python.exe",script=tools/"prepare.py";
    Check(Directory(tools) && Plain(exe) && Plain(script),"SourceModels requires ModelTools");
    STARTUPINFOW startup{};
    startup.cb=sizeof(startup);
    PROCESS_INFORMATION child{};
    auto command=L"\""+exe.wstring()+L"\" -I -B -X utf8 \""+script.wstring()+L"\"";
    Check(CreateProcessW(exe.c_str(),command.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
        nullptr,tools.c_str(),&startup,&child),"could not launch ModelTools");
    CloseHandle(child.hThread);
    DWORD code{};
    const bool ok=WaitForSingleObject(child.hProcess,INFINITE)==WAIT_OBJECT_0 &&
        GetExitCodeProcess(child.hProcess,&code) && !code;
    CloseHandle(child.hProcess);
    Check(ok,"model import failed, see .bingsang-rooms/model-error.txt");
    const auto cache=storage/"source-models";
    Check(Directory(cache),"invalid source model cache");
    const Config active(cache/"active.json");
    for (auto& entry:active.doc.GetObject()) {
        std::string slot(entry.name.GetString(),entry.name.GetStringLength());
        Check(!slot.empty() && slot.size()<=42 && slot.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_")==std::string::npos &&
            entry.value.IsObject() && entry.value.HasMember("output") && entry.value["output"].IsString(),
            "invalid model slot");
        const std::string digest=entry.value["output"].GetString();
        Check(digest.size()==64 && digest.find_first_not_of("0123456789abcdef")==std::string::npos,
            "invalid source model digest");
        auto target=fs::path("cstrike")/"models";
        if (!slot.starts_with("v_") && !slot.starts_with("w_") && !slot.starts_with("p_"))
            target/=(fs::path("player")/slot);
        target/=(slot+".mdl");
        auto found=byName.find(target.native());
        Check(found!=byName.end(),"missing target model");
        const auto model=cache/(digest+".mdl");
        WIN32_FILE_ATTRIBUTE_DATA info{};
        Check(Plain(model) && GetFileAttributesExW(model.c_str(),GetFileExInfoStandard,&info) &&
            !info.nFileSizeHigh && info.nFileSizeLow>=244 && info.nFileSizeLow<=goldcraft::http::max_file_size,
            "missing or oversized converted model");
        auto& file=files[found->second];
        file.modified=info.ftLastWriteTime;
        file.low=info.nFileSizeLow;
        file.high=0;
        file.overlay=model;
    }
    std::printf("Prepared %u imported models. See .bingsang-rooms/source-models/report.txt\n",
        unsigned(active.doc.MemberCount()));
}
void Settings::Prepare() {
    const auto start=Now();
    const auto base=root/L"cs";
    MakeDirectory(storage);
    for (unsigned i=0;i<capacity;++i) {
        auto slot=Slot(i);
        MakeDirectory(slot);
        auto marker=slot/L"managed-v1";
        if (!fs::exists(marker)) {
            Check(fs::is_empty(slot),"unmanaged room directory already exists");
            const std::array<Byte,4> magic{'B','S','R',1};
            Check(SaveNew(marker,magic),"mark managed room");
        }
        std::array<Byte,4> data{};
        DWORD n{};
        Check(SafeRead(marker,data,n) && data==std::array<Byte,4>{'B','S','R',1},"invalid room owner marker");
        auto game=slot/L"cs";
        MakeDirectory(game);
        const auto dll=game/L"swds.dll";
        if (fs::exists(dll)) {
            CheckPrivateFile(dll);
            HANDLE file=CreateFileW(dll.c_str(),GENERIC_WRITE,0,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
            Check(file!=INVALID_HANDLE_VALUE,"previous room still running");
            CloseHandle(file);
        }
    }
    auto collect=[&](const fs::path& rel,const WIN32_FIND_DATAW& item,bool directory) {
        if (Ignore(rel) || JournalOrLog(rel) || rel.filename()==L"gameplay.lock" ||
            rel.filename()==L"gameplay.json.bak1" || rel.filename()==L"gameplay.json.bak2") return false;
        if (directory) {directories.push_back(rel);return true;}
        Check(byName.emplace(rel.native(),files.size()).second,"duplicate game entry");
        files.push_back({rel,item.ftLastWriteTime,item.nFileSizeHigh,item.nFileSizeLow,Writeable(rel)});
        return false;
    };
    Walk(base,{},collect);
    PrepareSourceModels();
    for (unsigned i=0;i<capacity;++i) ResetSlot(i,true);
    std::printf("Prepared %u isolated slots, %u files, %u map selections in %llu ms.\n",capacity,unsigned(files.size()),
        unsigned(std::count_if(grades.begin(),grades.end(),[](Byte g){return g!=0;})),Now()-start);
}
}
