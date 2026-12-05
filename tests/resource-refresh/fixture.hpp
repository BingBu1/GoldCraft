// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "tests/csol-hud-style/surface_stub.hpp"
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <set>
#include <stdexcept>
namespace fixture {
inline int checks{};
inline bool trackFonts{};
inline void Check(bool value,const char* text){++checks;if(!value){std::cerr<<"FAIL "<<text<<'\n';std::exit(1);}}
struct Surface:vgui::HudTestSurface{
    std::set<int> deleted;
    int width=1280,height=960;
    void GetScreenSize(int& w,int& h)override{w=width;h=height;}
    bool DeleteTextureByID(int id)override{deleted.insert(id);return true;}
};
template<class T>std::vector<std::byte> Save(const T& value){
    std::vector<std::byte> bytes(sizeof(value));std::memcpy(bytes.data(),&value,sizeof(value));return bytes;
}
template<class T>bool Unchanged(const T& value,const std::vector<std::byte>& bytes){return !std::memcmp(&value,bytes.data(),sizeof(value));}
inline int Passed(){std::cout<<"PASS "<<checks<<" actual-owner checks\n";return 0;}
}
namespace csol::client {
metahook_api_t* api{};mh_interface_t* interfaces{};cl_enginefunc_t engine{};cl_exportfuncs_t downstream{};
engine_studio_api_t studio{};r_studio_interface_t* studioInterface{};ref_params_t view{};bool glewReady{};
void SynchronizeSession(){}
void MountResources(){}
#ifndef FIXTURE_RESOURCE_READER
std::vector<std::byte> ReadResource(const char*){throw std::runtime_error("unexpected fixture resource read");}
#endif
#ifndef FIXTURE_RESOURCE_TRANSACTION
bool ResourceFontIsTracked(void**){return fixture::trackFonts;}
#endif
}
#ifndef FIXTURE_FACTORY
CreateInterfaceFn Sys_GetFactory(HINTERFACEMODULE){return nullptr;}
#endif
