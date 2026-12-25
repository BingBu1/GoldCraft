// SPDX-License-Identifier: GPL-3.0-or-later
// Run only in a Windows user's interactive logon session. No database needed.
#include "../../tools/coin-store/local_admin.hpp"
#include <cstdio>

int main() try
{
    using namespace coins;
    const auto account = "fixture_" + RandomHex().substr(0, 20);
    const auto key = L"BingSang/PostgreSQL/bingsang_coins/127.0.0.1:55579/" +
        std::wstring(account.begin(), account.end());
    LocalAdmin entry("55579", account);
    PCREDENTIALW previous{};
    if (CredReadW(key.c_str(), CRED_TYPE_GENERIC, 0, &previous))
    {
        CredFree(previous);
        return 2;
    }
    Require(GetLastError() == ERROR_NOT_FOUND, "No credential vault");
    struct Cleanup
    {
        const std::wstring& key;
        ~Cleanup() { CredDeleteW(key.c_str(), CRED_TYPE_GENERIC, 0); }
    } cleanup{key};
    Secret source, result, unused;
    source.text = RandomHex() + "-测试";
    entry.Remember(source);
    Require(entry.Read(result) && result.text == source.text, "Credential did not round trip");
    Require(!LocalAdmin("55578", account).Read(unused) && !LocalAdmin("55579", account + "2").Read(unused),
        "Credential crossed ports or users");
    Require(CredDeleteW(key.c_str(), CRED_TYPE_GENERIC, 0) && !entry.Read(unused), "Temporary entry not removed");
    std::puts("Verified per-user local round trip, port and account isolation and deletion.");
    return 0;
}
catch (...) { return 1; }
