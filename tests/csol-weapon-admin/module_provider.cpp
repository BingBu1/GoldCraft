// SPDX-License-Identifier: GPL-3.0-or-later
#include <array>
#include <cstring>
#define EXT_FUNC
#include <interface.h>
#include "goldcraft/csol_weapon_admin_api.hpp"
namespace
{
bool available{};
int calls{};
std::array<int, 33> userids{};
class Provider final : public csol::IWeaponAdminService
{
public:
    int UserId(int slot) const override { return slot > 0 && slot < 33 ? userids[slot] : 0; }
    bool Catalog(std::uint32_t& generation, int& count) override { generation = 7; count = 2; return true; }
    bool Read(std::uint32_t generation, int index, csol::AdminWeaponInfo& output) override
    {
        if (generation != 7 || index < 0 || index >= 2) return false;
        output.id = index ? 896 : 191;
        std::strcpy(output.title, index ? "CoF Glock" : "Balrog-I");
        return true;
    }
    bool Give(std::uint32_t generation, int slot, int userid, int weapon) override
    {
        ++calls;
        return generation == 7 && slot == 2 && userid == UserId(slot) && (weapon == 191 || weapon == 896);
    }
} provider;
}
extern "C" __declspec(dllexport) IBaseInterface* CreateInterface(const char* name, int*)
{ return available && name && !std::strcmp(name, csol::WeaponAdminServiceVersion) ? &provider : nullptr; }
extern "C" __declspec(dllexport) void SetAvailable(int value) { available = value != 0; }
extern "C" __declspec(dllexport) void SetUserid(int slot, int value) { userids.at(slot) = value; }
extern "C" __declspec(dllexport) int Calls() { return calls; }
