// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "csol_enchant_state.hpp"

namespace csol
{
inline constexpr char EnchantMenuVersion[] = "CSOLEnchantMenu001";
using EnchantPopupListener = void (*)(int playerSlot, int userid, int hand);

// The trusted module checks ADMIN_CFG for settings and test grants. The game
// revalidates ownership and the quotation for every order, including free ones.
class IEnchantMenu : public IBaseInterface
{
public:
    virtual int UserId(int playerSlot) const = 0;
    virtual bool Read(int playerSlot, int userid, int hand, scenario::enchant::MenuState& state) = 0;
    virtual bool Submit(int playerSlot, int userid, const scenario::enchant::MenuOrder& order) = 0;
    virtual bool Debug(int playerSlot, int userid, int hand, int enchant, int level, int branch) = 0;
    virtual const char* Label(int enchant, int branch) const = 0;
    virtual void SetListener(EnchantPopupListener listener) = 0;
};
}
