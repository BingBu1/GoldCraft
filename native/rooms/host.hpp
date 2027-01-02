// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "network.hpp"
#include "worker_status.hpp"
#include "../engine/launcher_http.h"
#include <atomic>
#include <thread>
#include <vector>
#include <unordered_map>

namespace bing::rooms {
void CheckPublication(const fs::path& base);
struct Settings {
    fs::path root,storage;
    std::string bind,publicUrl,address;
    unsigned port{},tcp{},capacity{2},gameBase{28100},steamBase{26900},httpBase{28200};
    bool localTest{};
    Grades grades{};
    MapMask classicMaps{};
    fs::path Slot(unsigned i) const {
        return storage/(std::wstring(L"slot-")+(i<9?L"0":L"")+std::to_wstring(i+1));
    }
    static Settings Load(fs::path root,bool localTest);
    void Prepare();
    void ResetSlot(unsigned i,bool initial=false) const;
private:
    struct File {
        fs::path name;
        FILETIME modified;
        DWORD high,low;
        bool writeable;
        fs::path overlay;
    };
    void PrepareSourceModels();
    std::vector<File> files;
    std::vector<fs::path> directories;
    std::unordered_map<std::wstring,std::size_t> byName;
};
enum class State { Idle,Launching,Running,Retiring,Ended,Failed };
struct Worker {
    std::atomic<State> state{State::Idle};
    std::atomic_uint32_t scene{},players{};
    std::atomic_bool stop{};
    std::thread thread;
    void Launch(const Settings&,const Listing&);
    void Reset();
    ~Worker();
};
using Slots=std::array<Worker,MaxRooms>;
class Downloads {
    goldcraft::http::LauncherFiles launcher_;
    goldcraft::http::Server server_;
    goldcraft::http::Body scope_;
    const Settings& settings_;
    const Slots& slots_;
    goldcraft::http::LookupResult Request(const std::string& name);
public:
    Downloads(const Settings&,const Slots&);
    void Status(int online,int rooms);
    ~Downloads() {server_.stop();}
};
}
