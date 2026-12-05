// SPDX-License-Identifier: GPL-3.0-or-later
#include "native/csol/client/scenario/core/damage_display.cpp"
#include "native/csol/client/scenario/core/damage_styles.cpp"
#include "native/csol/client/scenario/core/damage_numbers.cpp"
#define FIXTURE_RESOURCE_READER
#include "fixture.hpp"
namespace fixture {std::string content,readPath;int releases{};bool alias{},legacy{};}
namespace csol::client {
void PrepareDamageGraphics(int){}
void ResetDamageGraphics(){}
void ShutdownDamageOptions(){}
void InvalidateDamageOptionResources(){++fixture::releases;}
bool ResourceContentExists(const char* path){return std::string_view(path)==damage::DownloadStyleResource?fixture::alias:fixture::legacy;}
std::vector<std::byte> ReadResource(const char* path){fixture::readPath=path;const auto& s=fixture::content;return {reinterpret_cast<const std::byte*>(s.data()),reinterpret_cast<const std::byte*>(s.data()+s.size())};}
}
int main(){using namespace csol::client;using fixture::Check;
    skins.push_back({});skins[0].id=1;const auto oldRevision=DamageCatalogRevision();
#ifdef OLD_OWNER
    ResetDamageDisplay();
#else
    InvalidateDamageResources();
#endif
    Check(DamageSkins().empty()&&DamageCatalogRevision()!=oldRevision,"old damage catalog actually removed");
    Check(fixture::releases==1,"damage image owner notified");
    fixture::content=R"({"FLOATING_DMG_STYLE":{"SKIN_TYPE":{"NEW":2},"STYLE_SET":[{"id":"NEW","SkinImage":"resource/FloatingDamage/new","AnimDuration":1,"Styles":[],"SubStyles":[]}]}})";
    std::string error;
    Check(ReloadDamageResources(error,true)&&fixture::readPath.empty()&&DamageSkins().empty(),"ordinary server can omit damage resources");
    fixture::legacy=true;
    Check(ReloadDamageResources(error)&&fixture::readPath==csol::damage::StyleResource,"loose legacy catalog remains usable");
    fixture::alias=true;
    Check(ReloadDamageResources(error,true)&&fixture::readPath==csol::damage::DownloadStyleResource,"published catalog takes precedence");
    Check(DamageSkins().size()==1&&DamageSkins()[0].id==2&&DamageCatalogRevision()!=oldRevision,"same count changes identity and UI revision");
    const auto revision=DamageCatalogRevision();fixture::content="bad";
    Check(!ReloadDamageResources(error,true)&&!error.empty()&&DamageCatalogRevision()==revision&&DamageSkins()[0].id==2,"corrupt published catalog cannot partially overwrite catalog");return fixture::Passed();}
