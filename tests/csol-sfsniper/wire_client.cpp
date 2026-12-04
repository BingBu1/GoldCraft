// SPDX-License-Identifier: GPL-3.0-or-later
#define CSOL_SFSNIPER_CLIENT_NO_MAIN
#include "client_sdk.cpp"
#undef main
#include "wire_sample.hpp"
namespace {
using namespace rail_client_fixture;
local_state_t Step(local_state_t snapshot){local_state_t to{};usercmd_t cmd{};cmd.buttons=IN_ATTACK;cmd.msec=10;
 Check(module->predict(&snapshot,&to,&cmd,0,100,123),"decoded railgun predictor accepted");
 Check(to.client.m_iId==181&&to.client.viewmodel==snapshot.client.viewmodel,"network model and identity preserved");return to;}
void Run(const char* file)
{
    rail_client_fixture::Run();std::ifstream input(file,std::ios::binary);sfsniper_wire::Require(bool(input),"decoded stream");
    sfsniper_wire::Sample s{};unsigned rows{},shots{},empty{},dead{},resumes{};
    while(sfsniper_wire::Read(input,s)){
        if(s.phase==0)module->reset();
        local_state_t from{};from.client=s.client;from.weapondata[0]=s.weapons[0];
        const auto result=Step(from);auto& w=result.weapondata[0];++rows;
        const bool alive=from.client.health>0&&!from.client.deadflag;
        const float restored=from.weapondata[0].m_fInZoom?35.f:from.client.fov;
        if(!alive){Check(w.m_iClip==from.weapondata[0].m_iClip,"dead decoded snapshot cannot shoot");++dead;}
        else{
            if(from.weapondata[0].m_fInZoom)++resumes;
            if(from.weapondata[0].m_iClip){Check(w.m_iClip==from.weapondata[0].m_iClip-1&&result.client.weaponanim==1,"decoded shot consumes one clip");++shots;}
            else{Check(w.m_iClip==0&&w.m_flNextPrimaryAttack>0,"decoded empty snapshot retains chamber and delay");++empty;}
            Check(result.client.fov==90&&bool(w.m_fInZoom)==(restored!=90),"decoded fire preserves proper zoom resume");
            if(restored!=90)Check(w.m_iWeaponState==int(restored),"decoded resume FOV retained");
            lw=0;const auto authoritative=Step(from);lw=1;
            Check(authoritative.weapondata[0].m_iClip==from.weapondata[0].m_iClip&&authoritative.client.fov==from.client.fov,"cl_lw0 leaves decoded authoritative controls");
        }
    }
    Check(rows==144&&shots==72&&empty==36&&dead==36&&resumes==54,"all decoded cases reached actual client predictor");
    std::cout<<"{\"checks\":"<<checks<<",\"failures\":"<<failures<<",\"snapshots\":"<<rows<<",\"shots\":"<<shots<<"}\n";
}
}
int main(int argc,char** argv){if(argc!=2)return 2;try{Run(argv[1]);return rail_client_fixture::failures?1:0;}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 2;}}
