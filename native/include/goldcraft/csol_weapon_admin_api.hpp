// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <cstdint>

// User-requested administration, separate from the deployed purchase ABI.
namespace csol
{
inline constexpr char WeaponAdminServiceVersion[] = "CSOLWeaponAdmin001";
struct AdminWeaponInfo
{
    std::int32_t id{}, category{};
    char title[128]{};
};
static_assert(sizeof(AdminWeaponInfo) == 136);

class IWeaponAdminService : public IBaseInterface
{
public:
    virtual int UserId(int slot) const = 0;
    virtual bool Catalog(std::uint32_t& generation, int& count) = 0;
    virtual bool Read(std::uint32_t generation, int index, AdminWeaponInfo& output) = 0;
    // Trusted plugin boundary. AMXX checks the current administrator; the
    // provider checks the target session, map and actual delivery readiness.
    virtual bool Give(std::uint32_t generation, int target, int userid, int weapon) = 0;
};
}
