// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace csol::siren_health
{
inline constexpr char Message[] = "CsoSirenHP";
inline constexpr int Bytes = 8;
struct Health
{
    int current{}, maximum{};
    bool operator==(const Health&) const = default;
};
}
