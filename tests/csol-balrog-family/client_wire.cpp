// SPDX-License-Identifier: GPL-3.0-or-later
// Reuse the event SDK's graphics and input boundaries, then feed the installed
// engine's decoded weapon slot to the normal registered prediction module.
#define main RifleSdkStandaloneMain
#include "rifle_client_sdk.cpp"
#undef main
#define presented Balrog3Presented
#define FireEvent Balrog3FireEvent
#include "../../native/csol/client/weapons/balrog3.cpp"
#undef FireEvent
#undef presented
#include "wire_sample.hpp"

int main(int argc, char** argv)
{
    using namespace balrog_wire_test;
    using namespace csol::client;
    try {
        if (argc != 2) return 2;
        Setup();
        const auto originalFive = definitions[0];
        unsigned frames{}, fires{}, deaths{}, resets{};
        std::ifstream file(argv[1], std::ios::binary);
        if (!file) throw std::runtime_error("missing engine output");
        Sample sample{};
        while (Read(file,sample)) {
            const int id = sample.id;
            if (id == 191 || id == 244 || sample.mastery != 0.f) continue;
            Select(id);
            const char* name = nullptr;
            if (id == 195) name="weapon_balrog3";
            if (id == 245) name="weapon_balrog3b";
            // The SDK inventory supplies the two B3 definitions while the
            // actual registrar dispatches all six IDs from the decoded stream.
            if (name) { definitions[0].id=id; definitions[0].name=name; }
            else definitions[0] = originalFive;
            auto* module = FindWeaponModule(id);
            Check(module && FindWeaponDefinition(id),"decoded inventory identity");
            if (!module || !FindWeaponDefinition(id)) return 1;
            if (sample.phase==equip || sample.phase==mapChange || sample.phase==reconnect) {
                module->initialize();
                ++resets;
            }
            local_state_t input{};
            input.client.m_iId=id; input.client.health=sample.health;
            input.client.deadflag=sample.deadflag; input.client.flags=sample.playerFlags;
            input.client.viewmodel=sample.viewmodel; input.client.fov=sample.fov;
            input.client.iuser3=sample.shootFlags; input.client.vuser4[1]=sample.reserve;
            input.client.m_flNextAttack=sample.nextAttack;
            input.weapondata[ActiveWeaponSlot] = sample.weapon;
            local_state_t output{}; usercmd_t command{};
            command.buttons=IN_ATTACK; command.msec=10;
            Check(module->predict(&input,&output,&command,0,100.,123),"actual prediction entry");
            Check(output.client.m_iId==id && output.client.viewmodel==sample.viewmodel,"same view and item after downstream prediction");
            const auto& weapon = output.weapondata[ActiveWeaponSlot];
            const bool alive=sample.health>0;
            const auto count=csol::balrog::UnpackCount({weapon.fuser2,weapon.fuser3});
            Check(count == csol::balrog::NextShot(sample.shots) || !alive,"count after delivered user command");
            if (alive) {
                const bool bcs=(id==195 || id==245) && sample.shots+1>csol::balrog::Balrog3Base.bcsLimit;
                Check(weapon.m_iClip == sample.clip-(bcs?0:1),"clip after actual prediction");
                Check(output.client.vuser4[1] == sample.reserve-(bcs?1.f:0.f),"reserve after actual prediction");
                ++fires;
            } else {
                Check(weapon.m_iClip==sample.clip && count==sample.shots,"dead player preserves clip and count");
                ++deaths;
            }
            ++frames;
        }
        Check(frames==64 && fires==52 && deaths==12 && resets==6,"all six IDs, two clocks and lifecycle samples");
        std::cout<<"{\"frames\":"<<frames<<",\"fired\":"<<fires<<",\"dead\":"<<deaths
                 <<",\"first\":"<<resets<<",\"checks\":"<<checks<<",\"failures\":"<<failures<<"}\n";
        return failures?1:0;
    } catch (const std::exception& ex) {std::cerr<<ex.what()<<'\n';return 2;}
}
