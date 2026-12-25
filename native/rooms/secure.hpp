// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "network.hpp"
#include <openssl/ssl.h>
#include <openssl/err.h>
#include <openssl/rand.h>
#include <openssl/x509.h>

namespace bing::rooms {
using Context=std::unique_ptr<SSL_CTX,decltype(&SSL_CTX_free)>;
using Fingerprint=std::array<Byte,32>;
struct Envelope {
    Id magic{0x31525342}; // BSR1
    Id link{};
};
constexpr unsigned MaxWire=1450;
static_assert(sizeof(Envelope)==8);
inline bool Tagged(Bytes b,Envelope& header) {
    if (b.size()<=sizeof(header) || b.size()>MaxWire) return false;
    std::memcpy(&header,b.data(),sizeof(header));
    return header.magic==Envelope{}.magic && header.link;
}
inline Context NewContext(bool server) {
    Check(OPENSSL_init_ssl(OPENSSL_INIT_NO_LOAD_CONFIG,nullptr)==1,"initializing DTLS");
    Context ctx(SSL_CTX_new(server?DTLS_server_method():DTLS_client_method()),SSL_CTX_free);
    Check(ctx && SSL_CTX_set_min_proto_version(ctx.get(),DTLS1_2_VERSION)==1 &&
        SSL_CTX_set_cipher_list(ctx.get(),"ECDHE-ECDSA-AES128-GCM-SHA256:ECDHE-ECDSA-AES256-GCM-SHA384")==1,"DTLS context");
    SSL_CTX_set_options(ctx.get(),SSL_OP_NO_COMPRESSION|SSL_OP_NO_RENEGOTIATION|SSL_OP_NO_TICKET);
    SSL_CTX_set_session_cache_mode(ctx.get(),SSL_SESS_CACHE_OFF);
    return ctx;
}
class Channel {
    std::unique_ptr<SSL,decltype(&SSL_free)> ssl_{nullptr,SSL_free};
    BIO* input_{},*output_{};
    std::array<unsigned char,24> cookie_{};
    Envelope tag_{};
    bool alive_{true};
    static int Cookie(SSL* s,unsigned char* dst,unsigned int* size) {
        auto& cookie=static_cast<Channel*>(SSL_get_app_data(s))->cookie_;
        if (RAND_bytes(cookie.data(),int(cookie.size()))!=1) return 0;
        std::copy(cookie.begin(),cookie.end(),dst);
        *size=unsigned(cookie.size());
        return 1;
    }
    static int CheckCookie(SSL* s,const unsigned char* bytes,unsigned int n) {
        auto& cookie=static_cast<Channel*>(SSL_get_app_data(s))->cookie_;
        return n==cookie.size() && CRYPTO_memcmp(cookie.data(),bytes,n)==0;
    }
    void CheckResult(int rc) {
        if (rc>0) return;
        const auto error=SSL_get_error(ssl_.get(),rc);
        if (error!=SSL_ERROR_WANT_READ && error!=SSL_ERROR_WANT_WRITE) alive_=false;
    }
public:
    static void ProtectServer(SSL_CTX* ctx) {
        SSL_CTX_set_cookie_generate_cb(ctx,Cookie);
        SSL_CTX_set_cookie_verify_cb(ctx,CheckCookie);
    }
    Channel(SSL_CTX* ctx,Id id,bool server):ssl_(SSL_new(ctx),SSL_free) {
        Check(bool(ssl_),"DTLS channel");
        tag_.link=id;
        if (!server) {
            do {Check(RAND_bytes(reinterpret_cast<Byte*>(&tag_.link),sizeof(Id))==1,"DTLS link ID");} while (!tag_.link);
        } else Check(RAND_bytes(cookie_.data(),int(cookie_.size()))==1,"DTLS cookie");
        input_=BIO_new(BIO_s_dgram_mem());
        output_=BIO_new(BIO_s_dgram_mem());
        SSL_set_bio(ssl_.get(),input_,output_);
        Check(input_ && output_,"DTLS datagram queues");
        SSL_set_app_data(ssl_.get(),this);
        SSL_set_options(ssl_.get(),SSL_OP_NO_QUERY_MTU|(server?SSL_OP_COOKIE_EXCHANGE:0));
        Check(SSL_set_mtu(ssl_.get(),1260)>0,"DTLS MTU");
        if (server) SSL_set_accept_state(ssl_.get());
        else SSL_set_connect_state(ssl_.get());
    }
    Channel(const Channel&)=delete;
    Channel& operator=(const Channel&)=delete;
    bool Ready() const {return alive_ && SSL_is_init_finished(ssl_.get());}
    bool Alive() const {return alive_;}
    Id Tag() const {return tag_.link;}
    bool Identity(Fingerprint& fingerprint) const {
        auto* cert=SSL_get0_peer_certificate(ssl_.get());
        unsigned n{};
        return Ready() && cert && X509_pubkey_digest(cert,EVP_sha256(),fingerprint.data(),&n)==1 && n==fingerprint.size();
    }
    void Start() {
        ERR_clear_error();
        CheckResult(SSL_do_handshake(ssl_.get()));
    }
    void Timer() {
        if (alive_ && !Ready() && DTLSv1_handle_timeout(ssl_.get())<0) alive_=false;
    }
    template<class F> void Drain(F send) {
        std::array<Byte,MaxWire> packet;
        std::memcpy(packet.data(),&tag_,sizeof(tag_));
        while (BIO_ctrl_pending(output_)>0) {
            int n=BIO_read(output_,packet.data()+sizeof(tag_),int(packet.size()-sizeof(tag_)));
            if (n<=0) {alive_=false;break;}
            send(Bytes{packet.data(),sizeof(tag_)+std::size_t(n)});
        }
    }
    void Write(Bytes raw) {
        if (!Ready() || raw.empty() || raw.size()>ControlLimit) return;
        ERR_clear_error();
        CheckResult(SSL_write(ssl_.get(),raw.data(),int(raw.size())));
    }
    template<class F> void Input(Bytes packet,F consume) {
        Envelope envelope;
        if (!alive_ || !Tagged(packet,envelope) || envelope.link!=tag_.link) return;
        auto raw=packet.subspan(sizeof(Envelope));
        if (BIO_write(input_,raw.data(),int(raw.size()))!=int(raw.size())) {alive_=false;return;}
        if (!Ready()) Start();
        std::array<Byte,ControlLimit+1> plain;
        while (Ready()) {
            ERR_clear_error();
            int n=SSL_read(ssl_.get(),plain.data(),int(plain.size()));
            if (n<=0) {CheckResult(n);break;}
            if (n<=int(ControlLimit)) consume(Bytes{plain.data(),std::size_t(n)});
        }
    }
};
}
