// SPDX-License-Identifier: GPL-3.0-or-later
// Inspect static registration in the exact linked DLL after normal CRT loading.
// RVAs and private Registry offsets come from its matching PDB, never fixed game offsets.
#include "../../native/csol/client/weapons/weapon_module.hpp"
#include "../../native/guest/cof/catalog.hpp"
#include <windows.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
namespace {
using namespace csol::client;int checks{},failures{};
void Check(bool value,const char* label){++checks;if(!value){++failures;std::fprintf(stderr,"FAIL %s\n",label);}}
template<class T>T Read(const unsigned char* p){T value;std::memcpy(&value,p,sizeof(value));return value;}
}
int main(int argc,char** argv){
 if(argc!=8)return 2;
 unsigned value[6]{};for(int i=0;i<6;++i){char* end{};value[i]=std::strtoul(argv[i+2],&end,0);if(!end||*end)return 2;}
 const auto [rva,orderedOffset,countOffset,invalidOffset,registrySize,descriptorSize]=std::array<unsigned,6>{value[0],value[1],value[2],value[3],value[4],value[5]};
 Check(sizeof(void*)==4&&sizeof(WeaponModule)==descriptorSize,"probe ABI matches actual PDB descriptor");
 for(int cycle=0;cycle<2;++cycle){
  HMODULE module=LoadLibraryExA(argv[1],nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
  if(!module){std::fprintf(stderr,"LoadLibrary failed %lu\n",GetLastError());return 2;}
  const auto* image=reinterpret_cast<const unsigned char*>(module);const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(image);
  const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS32*>(image+dos->e_lfanew);const auto size=nt->OptionalHeader.SizeOfImage;
  Check(nt->FileHeader.Machine==IMAGE_FILE_MACHINE_I386&&rva<size&&registrySize<=size-rva,"PDB registry extent belongs to exact x86 image");
  if(rva>=size||registrySize>size-rva)return 2;
  if(countOffset>registrySize-sizeof(unsigned)||invalidOffset>=registrySize)return 2;
  const auto* registry=image+rva;const auto moduleCount=Read<unsigned>(registry+countOffset);
  Check(moduleCount>0&&moduleCount<=csol::WeaponIdLimit,"full DLL CRT module count is bounded");
  Check(!Read<bool>(registry+invalidOffset),"full DLL registration has no conflict");
  if(!moduleCount||moduleCount>csol::WeaponIdLimit||orderedOffset>registrySize||moduleCount>(registrySize-orderedOffset)/4)return 2;
  const WeaponModule* expected[1024]{};
  int previousOrder{};
  for(unsigned i=0;i<moduleCount;++i){
   const auto* descriptor=Read<const WeaponModule*>(registry+orderedOffset+i*4);
   const auto address=reinterpret_cast<std::uintptr_t>(descriptor),base=reinterpret_cast<std::uintptr_t>(image);
   Check(address>=base&&address-base<=size&&descriptorSize<=size-(address-base),"registered descriptor belongs to linked image");
   if(address<base||address-base>size||descriptorSize>size-(address-base))return 2;
   Check(i==0||descriptor->order>previousOrder,"full DLL callback order is strictly increasing");previousOrder=descriptor->order;
   const auto count=descriptor->ids.size();const auto ids=reinterpret_cast<std::uintptr_t>(descriptor->ids.data());
   const bool spanValid=count>0&&count<=csol::WeaponIdLimit&&ids>=base&&ids-base<=size&&count<=(size-(ids-base))/sizeof(int);
   Check(spanValid,"ID span belongs to exact linked image");if(!spanValid)return 2;
   for(unsigned j=0;j<count;++j){const int id=descriptor->ids[j];const bool valid=csol::ExtendedWeaponId(id);
    Check(valid,"registered ID is valid extended equipment");if(!valid)return 2;
    Check(!expected[id],"each weapon ID has one descriptor");expected[id]=descriptor;}
  }
  for(unsigned id=0;id<1024;++id)Check(Read<const WeaponModule*>(registry+id*4)==expected[id],"full DLL by-ID table exact and unused cells empty");
  // Each selectable Balrog variant must register its own host ID on every DLL load.
  constexpr int balrogIds[]{191, 244, 195, 245, 177, 243, 172, 242, 1020, 1021};
  for (const int id : balrogIds)
   Check(expected[id] != nullptr, "selectable Balrog has a linked weapon descriptor");
  const auto* saw = expected[193];
  Check(saw && saw->ammoKind == csol::hud_style::AmmoKind::Magazine && saw->ammoSprite &&
        !std::strcmp(saw->ammoSprite, "sprites/640hud21.spr") && saw->ammoRect.left == 0 &&
        saw->ammoRect.right == 24 && saw->ammoRect.top == 226 && saw->ammoRect.bottom == 250,
        "linked chainsaw owns its original fuel icon");
  struct AmmoContract { int id; const char* sprite; wrect_t rect; };
  for (const AmmoContract icon : {AmmoContract{181,"sprites/csol/640hud2.spr",{221,245,72,96}},
                                  AmmoContract{228,"sprites/csol/640hud7.spr",{192,216,124,148}}}) {
   const auto* weapon = expected[icon.id];
   Check(weapon && weapon->predict && weapon->ammoKind == csol::hud_style::AmmoKind::Total &&
         weapon->ammoSprite && !std::strcmp(weapon->ammoSprite, icon.sprite) &&
         weapon->ammoRect.left == icon.rect.left && weapon->ammoRect.right == icon.rect.right &&
         weapon->ammoRect.top == icon.rect.top && weapon->ammoRect.bottom == icon.rect.bottom,
         "linked railgun and JANUS own their prediction and single-count HUD");
  }
  unsigned guestCrosshairs{};
  for(const auto& firearm:guest::cof::Firearms){
   const auto* descriptor=expected[firearm.hostId];
   Check(descriptor&&descriptor->ammoKind==csol::hud_style::AmmoKind::Magazine&&!descriptor->dynamicCrosshair,
         "every current guest firearm has its actual independent HUD descriptor");
   if(descriptor){
    const std::string sprite="sprites/guest/cof/"+std::string(guest::cof::FirearmKeys[static_cast<unsigned>(firearm.identity)])+"_ammo.spr";
    Check(descriptor->ammoSprite&&!std::strcmp(descriptor->ammoSprite,sprite.c_str())&&descriptor->ammoRect.right==32&&descriptor->ammoRect.bottom==32,
          "linked guest descriptor owns its correct original ammunition icon");
    if(descriptor->drawHud)++guestCrosshairs;
   }
  }
  Check(guestCrosshairs==1,"full DLL dispatches one shared guest crosshair");
  Check(FreeLibrary(module)!=0,"full DLL unload succeeds without engine initialization");
 }
 std::printf("DLL registry checks=%d failures=%d\n",checks,failures);return failures?1:0;
}
