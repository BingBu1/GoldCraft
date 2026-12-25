// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "secure.hpp"
#include <dpapi.h>

namespace bing::rooms {
// Keep the operator key outside all download roots. Only the Windows account
// that initialized this installation can reopen its DPAPI-protected identity.
inline Context ServerIdentity(const fs::path& file) {
    auto context=NewContext(true);
    using KeyPtr=std::unique_ptr<EVP_PKEY,decltype(&EVP_PKEY_free)>;
    KeyPtr key(nullptr,EVP_PKEY_free);
    if (fs::exists(file)) {
        std::array<Byte,4096> encoded{};
        DWORD length{};
        Check(SafeRead(file,encoded,length),"read server identity");
        DATA_BLOB input{length,encoded.data()},output{};
        Check(CryptUnprotectData(&input,nullptr,nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output)!=0,
            "room identity belongs to a different Windows account");
        const auto* ptr=output.pbData;
        key.reset(d2i_AutoPrivateKey(nullptr,&ptr,long(output.cbData)));
        SecureZeroMemory(output.pbData,output.cbData);
        LocalFree(output.pbData);
        Check(bool(key),"decode room identity");
    } else {
        key.reset(EVP_PKEY_Q_keygen(nullptr,nullptr,"EC","prime256v1"));
        Check(bool(key),"create server identity");
        unsigned char* der{};
        int n=i2d_PrivateKey(key.get(),&der);
        Check(n>0,"serialize room identity");
        DATA_BLOB input{DWORD(n),der},output{};
        bool ok=CryptProtectData(&input,L"BingSang Rooms",nullptr,nullptr,nullptr,CRYPTPROTECT_UI_FORBIDDEN,&output)!=0;
        OPENSSL_clear_free(der,n);
        Check(ok,"protect room identity");
        ok=SaveNew(file,Bytes{output.pbData,output.cbData});
        LocalFree(output.pbData);
        Check(ok,"save room identity");
    }
    std::unique_ptr<X509,decltype(&X509_free)> cert(X509_new(),X509_free);
    Check(cert && X509_set_version(cert.get(),2)==1 && ASN1_INTEGER_set(X509_get_serialNumber(cert.get()),1)==1 &&
        X509_gmtime_adj(X509_getm_notBefore(cert.get()),-3600) &&
        X509_gmtime_adj(X509_getm_notAfter(cert.get()),31536000L) &&
        X509_set_pubkey(cert.get(),key.get())==1,"room certificate");
    auto* name=X509_get_subject_name(cert.get());
    Check(X509_NAME_add_entry_by_txt(name,"CN",MBSTRING_ASC,reinterpret_cast<const Byte*>("BingSang Rooms"),-1,-1,0)==1 &&
        X509_set_issuer_name(cert.get(),name)==1 && X509_sign(cert.get(),key.get(),EVP_sha256())>0 &&
        SSL_CTX_use_certificate(context.get(),cert.get())==1 &&
        SSL_CTX_use_PrivateKey(context.get(),key.get())==1 &&
        SSL_CTX_check_private_key(context.get())==1,"install server identity");
    Channel::ProtectServer(context.get());
    return context;
}
}
