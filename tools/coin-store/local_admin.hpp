// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "files.hpp"
#include <wincred.h>

namespace coins {
// Only an explicit local setup can use this account. Existing game credentials
// and the read-only ledger check never enter the administrator path.
class LocalAdmin
{
    std::wstring user_, target_;
    struct Credential
    {
        PCREDENTIALW record{};
        ~Credential()
        {
            if (!record) return;
            if (record->CredentialBlob)
                SecureZeroMemory(record->CredentialBlob, record->CredentialBlobSize);
            CredFree(record);
        }
    };

public:
    LocalAdmin(const std::string& port, const std::string& user)
        : user_(user.begin(), user.end()),
          target_(L"BingSang/PostgreSQL/bingsang_coins/127.0.0.1:" +
                  std::wstring(port.begin(), port.end()) + L"/" + user_) {}

    bool Read(Secret& password) const
    {
        Credential c;
        if (!CredReadW(target_.c_str(), CRED_TYPE_GENERIC, 0, &c.record)) return false;
        const auto& r = *c.record;
        if (!r.UserName || r.UserName != user_ || !r.CredentialBlob || !r.CredentialBlobSize ||
            r.CredentialBlobSize > CRED_MAX_CREDENTIAL_BLOB_SIZE || r.CredentialBlobSize % sizeof(wchar_t))
            return false;
        const auto* chars = reinterpret_cast<const wchar_t*>(r.CredentialBlob);
        const int count = int(r.CredentialBlobSize / sizeof(wchar_t));
        if (std::wstring_view(chars, count).find(L'\0') != std::wstring_view::npos) return false;
        const int size = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, chars, count, nullptr, 0, nullptr, nullptr);
        if (size <= 0) return false;
        password.text.resize(size);
        Require(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, chars, count, password.text.data(),
            size, nullptr, nullptr) == size, "Cannot read the saved local administrator credential.");
        return true;
    }

    // A failed cache write must never undo or conceal a verified database upgrade.
    void Remember(const Secret& password)
    {
        struct Buffer
        {
            std::array<wchar_t, CRED_MAX_CREDENTIAL_BLOB_SIZE / sizeof(wchar_t)> text{};
            ~Buffer() { SecureZeroMemory(text.data(), sizeof(text)); }
        } buf;
        const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, password.text.data(),
            int(password.text.size()), buf.text.data(), int(buf.text.size()));
        CREDENTIALW r{};
        r.Type = CRED_TYPE_GENERIC;
        r.TargetName = target_.data();
        r.UserName = user_.data();
        r.Persist = CRED_PERSIST_LOCAL_MACHINE;
        r.CredentialBlob = reinterpret_cast<BYTE*>(buf.text.data());
        r.CredentialBlobSize = DWORD(count * sizeof(wchar_t));
        if (count > 0 && CredWriteW(&r, 0))
            std::puts("Saved for this Windows user on this computer in Credential Manager.");
        else
            std::puts("Ledger verified. Windows did not save the administrator credential.");
    }
};
}
