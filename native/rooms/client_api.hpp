// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "protocol.hpp"

namespace bing::rooms {
// The DLL owns all allocations passed as opaque handles. Only the game's
// main thread calls this API, and no callbacks run on the network thread.
// Internal View layout changed. Reject mixed local DLLs even though the
// external gateway continues to speak v3.
constexpr unsigned ClientInterfaceVersion=4;
struct ClientAPI {
    unsigned size, version, requestSize, stateSize;
    void* (__cdecl *open)(const char* ip,unsigned port,const Name* name,const wchar_t* profiles);
    void (__cdecl *destroy)(void* handle);
    bool (__cdecl *submit)(void* handle,const Request* request);
    void (__cdecl *snapshot)(void* handle,ClientState* state);
    bool (__cdecl *retry)(void* handle);
};
using GetAPI=const ClientAPI* (__cdecl *)();
inline bool Compatible(const ClientAPI* api) {
    return api && api->size==sizeof(ClientAPI) && api->version==ClientInterfaceVersion &&
        api->requestSize==sizeof(Request) && api->stateSize==sizeof(ClientState) &&
        api->open && api->destroy && api->submit && api->snapshot && api->retry;
}
}
