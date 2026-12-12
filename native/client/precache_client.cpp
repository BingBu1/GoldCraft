#include <metahook.h>
#include <com_model.h>
#include <custom.h>
#include <entity_types.h>
#include <cvardef.h>
#include <gl/GL.h>
#include "precache_client.hpp"
#include "goldcraft/precache_protocol.hpp"
#include "goldcraft/precache_api.h"
#include "goldcraft/connection_api.h"
#include "goldcraft/sound_precache_api.h"
#include "goldcraft/precache_ready_api.h"
#include "goldcraft/resource_sync.hpp"
#include "goldcraft/manifest_delta.hpp"
#include <algorithm>
#include <array>
#include <cctype>
#include <cstring>
#include <deque>
#include <iomanip>
#include <limits>
#include <ostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

extern cl_enginefunc_t gEngfuncs;

namespace goldcraft::client_precache {
namespace {
static_assert(sizeof(model_t) == 392);
static_assert(offsetof(model_t, submodels) == 124 && offsetof(model_t, texinfo) == 172);
static_assert(offsetof(model_t, numsurfaces) == 176 && offsetof(model_t, surfaces) == 180);
static_assert(sizeof(resource_t) == 136 && offsetof(resource_t, pNext) == 128);
struct Sound { char name[64]{}; cache_user_t cache{}; int servercount = 0; };
struct CRC { int enabled = 0, checked = 0; unsigned initial = 0; };
struct Model { model_t model{}; CRC crc{}; };
struct Consistency {
    resource_t* resource = nullptr;
    int sound = 0, resource_index = 0;
    unsigned value = 0;
    int check_type = 0;
    float mins[3]{}, maxs[3]{};
};
static_assert(sizeof(Sound) == 72 && offsetof(Sound, cache) == 64 && offsetof(Sound, servercount) == 68);
static_assert(sizeof(Consistency) == 44);

metahook_api_t* api = nullptr;
void* engine = nullptr;
bool enabled = false, extended = false, receiving = false;
std::uint64_t connection_generation_value = 1;
bool connection_hooks_ready = false;
DWORD connection_owner_thread = 0;
// Close the new token too while an original cleanup can reenter before clearing
// its old tables. A non-returning original leaves this query unavailable.
bool sound_query_retiring = false;
std::uint64_t pending_manifest_send{};
unsigned manifest_ack_sends{};
unsigned model_scan_deferred = 0, model_scan_brushes = 0, model_scan_native = 0;
bool precache_ready_hook_installed = false;
GoldCraftPrecacheReadyCallback precache_ready_callback = nullptr;
GoldCraftPrecacheReadyCallback precache_retired_callback = nullptr;
bool precache_retired_dispatching = false;
void* precache_ready_context = nullptr;
std::uint64_t precache_ready_subscription = 0, precache_ready_next = 1;
std::uint64_t precache_ready_delivered = 0;
using PrecacheClock = std::chrono::steady_clock;
constexpr auto NativeSliceBudget = std::chrono::milliseconds(40);
enum class NativePrecachePhase { idle, arming, checkingFiles, loading, running, registering };
struct NativePrecache {
    NativePrecachePhase phase{};
    PrecacheClock::time_point deadline{};
    unsigned completed{}, total{}, slices{};
    unsigned fileOrdinal{}, fileSlices{};
    bool firstFile{}, started{}, yielded{};
    resource_timing::Counter fileChecks;
} native_precache;
bool slicing_precache{}, slicing_file_checks{};
void notify_precache_retired(std::uint64_t generation) noexcept;
void retire_connection() noexcept {
    const auto retired_generation = connection_generation_value;
    native_precache = {};
    slicing_precache = slicing_file_checks = false;
    sound_query_retiring = true;
    pending_manifest_send = 0;
    precache_ready_delivered = 0;
    if (connection_generation_value)
        connection_generation_value = connection_generation_value == std::numeric_limits<std::uint64_t>::max() ?
            0 : connection_generation_value + 1;
    notify_precache_retired(retired_generation);
}
void (*reset_observer)() = nullptr;
void (*clear_state_observer)() = nullptr;
bool legacy_manifest_received = false;
bool client_media_enabled = false;
ResourceSyncCallbacks sync_callbacks;
bool sync_registered{};
int sync_advertised = -1;
std::vector<resource_update::Resource> sync_resources;
resource_sync::ManifestTable committed_table, incoming_table;
resource_sync::Digest target_digest{};
unsigned reused_records{};
std::uint64_t manifest_generation{};
unsigned manifest_version{};
bool sync_waiting{};
bool (*native_download_gate)(){};
bool native_download_waiting{};
bool native_download_has_message{};
std::string native_download_message;
unsigned brass_reads = 0, high_brass_reads = 0, last_brass_model = 0;
int (__cdecl* client_read_short)() = nullptr;
int (__cdecl* client_read_long)() = nullptr;
int* client_bad_read = nullptr;
int* client_shadow_index = nullptr;
std::string install_failure;
unsigned manifest_total = 0, manifest_next = 0, manifests = 0, resets = 0;
unsigned high_model_reads = 0, high_sound_reads = 0, high_model_lookups = 0;
unsigned last_model_read = 0, last_sound_read = 0, last_model_lookup = 0;
// CL_LoadModel (HL10210 10196110) scans from slot 1 to the first null
// pointer, without reading a capacity. Keep its terminator outside the
// addressable model slots, including when the manifest fills every slot.
std::vector<model_t*> models(513);
size_t model_slots() { return models.size() - 1; }
std::vector<Sound*> sounds(512);
std::vector<resource_t*> resources;
std::vector<Consistency> checks;
std::vector<std::unique_ptr<Model>> extra_models;
std::unordered_map<const model_t*, unsigned> extra_model_indices;
std::vector<std::unique_ptr<Sound>> extra_sounds;
std::unordered_map<std::string, model_t*> models_by_name;
std::unordered_map<std::string, Sound*> sounds_by_name;
std::vector<Model*> reusable_models;
std::vector<Sound*> reusable_sounds;
int sound_cache_epoch = -1;
std::deque<cl_entity_t> static_entities;
struct SoundObservation { unsigned index; bool ambient; std::string name; };
std::deque<SoundObservation> sound_observations;
struct BrassObservation { unsigned index; std::string name; };
std::deque<BrassObservation> brass_observations;
std::unordered_map<const model_t*, std::unique_ptr<std::array<cache_user_t, 32>>> skin_caches;

model_t* original_models = nullptr;
model_t** legacy_model_precache = nullptr;
Sound** legacy_sound_precache = nullptr;
CRC* original_crcs = nullptr;
int* original_model_count = nullptr;
Sound** original_sounds = nullptr;
int* original_sound_count = nullptr;
// HL10210 reads this scalar directly (mov ecx,[cl.servercount]); it is not
// another pointer. Keep the declaration tied to instructions, not IDA types.
int* server_count = nullptr;
// HL10210 101A13B0 activates state 5 only after signon 2. The same
// pair guards CL_RegisterResources at 101A8580. These are scalar DWORDs.
int* sound_connection_state = nullptr;
int* sound_signon = nullptr;
int* consistency_count = nullptr;
int* force_consistency = nullptr;
int* read_count = nullptr;
int* bad_read = nullptr;
resource_t* needed = nullptr;
void* net_message = nullptr;

void (__cdecl* start_bits)(void*) = nullptr;
void (__cdecl* end_bits)(void*) = nullptr;
unsigned (__cdecl* read_bits)(int) = nullptr;
int (__cdecl* read_short)() = nullptr;
int (__cdecl* read_long)() = nullptr;
int (__cdecl* read_byte)() = nullptr;
float (__cdecl* read_coord)(void*) = nullptr;
const char* (__cdecl* read_string)() = nullptr;
int (__cdecl* read_data)(void*, int) = nullptr;
void* (__cdecl* zero_alloc)(unsigned) = nullptr;
void (__cdecl* unmunge)(void*, int, int) = nullptr;
void (__cdecl* loading_text)(const char*) = nullptr;
void (__cdecl* start_download_original)(const char*, int) = nullptr;
void (__cdecl* host_error)(const char*, ...) = nullptr;
void* (__cdecl* cache_check)(cache_user_t*) = nullptr;
void (__cdecl* cache_free)(cache_user_t*) = nullptr;
model_t* (__cdecl* load_model)(model_t*, int, int) = nullptr;
struct ModelLoadTiming {
    resource_timing::Counter calls;
    std::array<char, 64> slowest{};
};
std::array<ModelLoadTiming, 4> model_load_timing;
model_t* __cdecl timed_load_model(model_t* model, int crash, int crc) {
    // Host_Error can longjmp: only trivial locals precede the native call.
    const auto started = std::chrono::steady_clock::now();
    auto* result = load_model(model, crash, crc);
    const auto milliseconds = std::chrono::duration<double, std::milli>(
        std::chrono::steady_clock::now() - started).count();
    const auto type = result ? static_cast<unsigned>(result->type) : 4u;
    auto& timing = model_load_timing[type < 4 ? type : 3];
    if (milliseconds > timing.calls.maxMs && model) {
        std::memcpy(timing.slowest.data(), model->name, timing.slowest.size());
        timing.slowest.back() = 0;
    }
    timing.calls.Add(milliseconds);
    return result;
}

// Target of the reviewed precache CALL (the engine's Mod_ForName) and the
// state of the selective lazy precache below.
model_t* (__cdecl* precache_for_name)(const char*, int, int) = nullptr;
cvar_t* lazy_players = nullptr;
bool sync_verified = false;
unsigned deferred_models = 0;
model_t* (__cdecl* find_model_original)(int, const char*) = nullptr;
Sound* (__cdecl* find_sound_original)(const char*, int*) = nullptr;
void (__cdecl* clear_models_original)() = nullptr;
int (__cdecl* clear_client_original)() = nullptr;
void (__cdecl* parse_resources_original)() = nullptr;
void (__cdecl* disconnect_original)() = nullptr;
int (__cdecl* check_client_state_original)() = nullptr;
model_t* (__cdecl* model_for_index_original)(int) = nullptr;
void (__cdecl* need_crc_original)(const char*, int) = nullptr;
int (__cdecl* validate_crc_original)(const char*, unsigned) = nullptr;

void* resolve(const char* name, mh_gamesymbol_kind_t kind) {
    const auto symbol = std::string("GoldCraft_") + name;
    void* address = nullptr;
    const auto status = api->ResolveGameSymbol(engine, symbol.c_str(), kind, &address);
    if (status != MH_GAMESYMBOL_OK)
        throw std::runtime_error(symbol + ": " + api->GetGameSymbolStatusString(status));
    return address;
}
template<class T> void function(T& target, const char* name) {
    target = reinterpret_cast<T>(resolve(name, MH_GAMESYMBOL_KIND_FUNCTION));
}
template<class T> void global(T& target, const char* name) {
    target = reinterpret_cast<T>(resolve(name, MH_GAMESYMBOL_KIND_GLOBAL));
}
void resolve_sound_precache_query() noexcept {
    // Optional independent query; failure must not disable existing precache.
    // The containing install already verified this engine's exact CRC/catalog.
    try {
        global(sound_connection_state, "sound_query_cls_state");
        global(sound_signon, "sound_query_cls_signon");
    } catch (const std::exception&) {
        sound_connection_state = sound_signon = nullptr;
    }
}
bool precache_ready_available() noexcept {
    return connection_owner_thread == GetCurrentThreadId() &&
        enabled && connection_hooks_ready && precache_ready_hook_installed &&
        sound_connection_state && sound_signon;
}
void notify_precache_retired(std::uint64_t generation) noexcept {
    if (!precache_ready_available() || !generation || precache_retired_dispatching ||
        !precache_ready_subscription || !precache_retired_callback) return;
    const auto callback = precache_retired_callback;
    void* const context = precache_ready_context;
    // Nested cleanup must still advance authority, but cannot recurse through
    // the same synchronous retirement observer. Registration survives both.
    precache_retired_dispatching = true;
    callback(context, generation);
    precache_retired_dispatching = false;
}
std::uint64_t subscribe_precache_ready(GoldCraftPrecacheReadyCallback callback,
    GoldCraftPrecacheReadyCallback retired, void* context) noexcept {
    if (!precache_ready_available() || (!callback && !retired) || !precache_ready_next) return 0;
    const auto token = precache_ready_next;
    precache_ready_next = token == std::numeric_limits<std::uint64_t>::max() ? 0 : token + 1;
    precache_ready_callback = callback;
    precache_retired_callback = retired;
    precache_ready_context = context;
    precache_ready_subscription = token;
    return token;
}
std::uint32_t unsubscribe_precache_ready(std::uint64_t token) noexcept {
    if (!precache_ready_available() || !token || token != precache_ready_subscription) return 0;
    precache_ready_subscription = 0;
    precache_ready_callback = nullptr;
    precache_retired_callback = nullptr;
    precache_ready_context = nullptr;
    return 1;
}
int __cdecl check_client_state() {
    // Reject foreign threads before reading any mutable listener state.
    if (!precache_ready_available()) return check_client_state_original();
    // HL10210 101A13B0, called at 101D466D: only 3/4 + signon 2 writes state 5.
    // Its GameUI tail can reenter cleanup/replacement. Snapshot only trivial
    // scalars before the original; a Host_Error longjmp never reports ready.
    const auto generation = connection_generation_value;
    const auto subscription = precache_ready_subscription;
    const auto callback = precache_ready_callback;
    void* const context = precache_ready_context;
    const bool transition = !sound_query_retiring &&
        generation && subscription && callback && *sound_signon == 2 &&
        (*sound_connection_state == 3 || *sound_connection_state == 4);
    const int result = check_client_state_original();
    if (transition && precache_ready_available() && !sound_query_retiring &&
        generation == connection_generation_value && subscription == precache_ready_subscription &&
        callback == precache_ready_callback && *sound_connection_state == 5 && *sound_signon == 2 &&
        precache_ready_delivered != generation) {
        // Consume before calling: recursive same-connection transitions cannot
        // notify twice. Never touch the borrowed callback/context afterward.
        precache_ready_delivered = generation;
        callback(context, generation);
    }
    return result;
}
void install_precache_ready_hook() noexcept {
    // Optional independent capability; a missing exact symbol keeps it absent.
    try {
        auto* target = resolve("CL_CheckClientState", MH_GAMESYMBOL_KIND_FUNCTION);
        precache_ready_hook_installed = api->InlineHook(target,
            reinterpret_cast<void*>(check_client_state),
            reinterpret_cast<void**>(&check_client_state_original)) != nullptr;
    } catch (const std::exception&) {
        precache_ready_hook_installed = false;
    }
}
template<class T> bool hook(const char* name, T replacement, T& original) {
    if (!api->InlineHook(resolve(name, MH_GAMESYMBOL_KIND_FUNCTION),
        reinterpret_cast<void*>(replacement), reinterpret_cast<void**>(&original)))
    {
        api->SysError("GoldCraft: failed to install %s", name);
        return false;
    }
    return true;
}

enum class Table { models, sounds };
struct TablePatch { const char* name; Table table; unsigned offset; };
// This list only includes reviewed pointer operands. The adjacent event-table
// boundary and model-count global must remain at their original addresses.
#include "precache_table_patches.inc"
struct BoundPatch { void* address; Table table; unsigned offset; };
std::vector<BoundPatch> table_patches;
void* sound_end_patch = nullptr;
void* consistency_table_patch = nullptr;
void* consistency_bits_patch = nullptr;
std::array<void*, 5> model_limits{};
std::vector<std::pair<void*, void*>> wire_calls;
void* static_parser_slot = nullptr;
DWORD legacy_sound_end = 0, legacy_consistency_table = 0;
byte legacy_consistency_bits = 0;
struct ConnectionPatch {
    void* address;
    std::vector<byte> original, replacement;
};
std::vector<ConnectionPatch> connection_patches;

// Resolve/verify at plugin load, but leave stock instructions in place until
// this connection receives a matching GoldCraft manifest. Restore exact bytes
// at teardown; another server must never inherit a previous server's protocol.
void prepare_patch(void* address, const void* replacement, unsigned size) {
    const auto* before = static_cast<const byte*>(address);
    const auto* after = static_cast<const byte*>(replacement);
    connection_patches.push_back({address, {before, before + size}, {after, after + size}});
    if (extended) api->WriteMemory(address, connection_patches.back().replacement.data(), size);
}

struct ManifestNetwork {
    void (__cdecl* transmit)(void*, int, byte*){};
    void (__cdecl* check_prediction)(){};
    void* channel{};
    const byte* after_read{};
    const int *state{}, *uploading{}, *demo{}, *local_server{};

    bool loading() const noexcept {
        return connection_hooks_ready && !sound_query_retiring && connection_generation_value &&
            *state == 3 && !*uploading && !*demo && !*local_server;
    }
} manifest_network;

void __cdecl send_after_packets() {
    if (GetCurrentThreadId() == connection_owner_thread) {
        const auto pending = std::exchange(pending_manifest_send, 0);
        // The last chunk can complete in this frame. Connection retirement
        // and transitions out of signon invalidate the pending send.
        if (pending && pending == connection_generation_value && manifest_network.loading()) {
            ++manifest_ack_sends;
            manifest_network.transmit(manifest_network.channel, 0, nullptr);
        }
    }
    manifest_network.check_prediction();
}

bool is_call_to(const byte* site, const void* target) {
    std::uint32_t displacement{};
    std::memcpy(&displacement, site + 1, sizeof(displacement));
    return *site == 0xe8 && DWORD(site) + 5 + displacement == DWORD(target);
}

resource_t* resources_on_hand{};
int (__cdecl* precache_resources_original)(){};
void (__cdecl* batch_resource_request)(){};
const byte* precache_after_loading_ui{};
const byte* precache_loop_body{};
const byte* precache_return_incomplete{};
int (__cdecl* native_file_check)(const char*){};

const byte* file_dispatch_body{};
const byte* file_cookie_return{};

bool can_slice_files() noexcept {
    return extended && sync_verified && !receiving && manifest_network.state &&
        manifest_network.loading() && GetCurrentThreadId() == connection_owner_thread;
}

// The original downloader owns every lookup and RES_WASMISSING update. Yield
// only between nodes of its all-present prefix. Once a missing item is found,
// the native stack keeps its byte sum and completes the transfer decision.
resource_t* __cdecl next_file_in_slice(resource_t* node, unsigned missingBytes) noexcept {
    const bool first = std::exchange(native_precache.firstFile, false);
    const unsigned ordinal = native_precache.fileOrdinal;
    if (ordinal >= resources.size() || missingBytes) {
        slicing_file_checks = false;
        return node;
    }
    auto* current = node;
    if (first) {
        // Never retain the native iterator across frames. If a callback has
        // relinked the prefix, run the stock pass from its actual head.
        for (unsigned i = 0; i < ordinal; ++i) {
            if (current != resources[i] || !current || current == needed) {
                slicing_file_checks = false;
                return node;
            }
            current = current->pNext;
        }
    }
    if (current != resources[ordinal] || !current || current == needed ||
        (ordinal && (resources[ordinal - 1]->ucFlags & RES_WASMISSING))) {
        slicing_file_checks = false;
        return node;
    }
    if (!first && PrecacheClock::now() >= native_precache.deadline) {
        native_precache.phase = NativePrecachePhase::checkingFiles;
        slicing_file_checks = false;
        return nullptr;
    }
    ++native_precache.fileOrdinal;
    return current;
}

// At 101A8E62 ESI is the next live node, EDI the native missing-byte sum.
// The prologue/cookie belong to CL_StartResourceDownloading on every entry.
__declspec(naked) void file_budget_thunk() {
    __asm {
        cmp byte ptr [slicing_file_checks], 0
        je dispatch_file
        cmp dword ptr [ebp+0Ch], 0
        jne dispatch_file
        push edi
        push esi
        call next_file_in_slice
        add esp, 8
        test eax, eax
        jz yield_files
        mov esi, eax
    dispatch_file:
        mov eax, [esi+40h]
        cmp eax, 5
        jmp dword ptr [file_dispatch_body]
    yield_files:
        pop edi
        pop esi
        jmp dword ptr [file_cookie_return]
    }
}

void run_file_slice(const char* message) {
    native_precache.phase = NativePrecachePhase::arming;
    native_precache.firstFile = true;
    native_precache.deadline = PrecacheClock::now() + NativeSliceBudget;
    ++native_precache.fileSlices;
    slicing_file_checks = true;
    start_download_original(message, 0);
    slicing_file_checks = false;
}

int __cdecl timed_file_check(const char* name) {
    const auto start = PrecacheClock::now();
    const int result = native_file_check(name);
    native_precache.fileChecks.Add(std::chrono::duration<double, std::milli>(PrecacheClock::now() - start).count());
    return result;
}

bool current_native_precache() noexcept {
    return extended && sync_verified && connection_generation() &&
        !sound_query_retiring && manifest_network.state && *manifest_network.state == 4 &&
        !*manifest_network.uploading && !*manifest_network.demo && !*manifest_network.local_server;
}

int __cdecl defer_native_precache() {
    auto& phase = native_precache.phase;
    if (phase == NativePrecachePhase::idle || !current_native_precache())
        return precache_resources_original();
    if (phase != NativePrecachePhase::arming)
        return 0;

    // Both native callers register only on a nonzero result. Use the batch
    // continuation after the entire on-hand list is ready. The stock path
    // still handles a native transfer that has outstanding files.
    if (needed->pNext == needed) {
        unsigned remaining = 0, visited = 0;
        auto* resource = resources_on_hand->pNext;
        for (; resource && resource != resources_on_hand && visited < 32768; resource = resource->pNext, ++visited)
            remaining += (resource->ucFlags & RES_PRECACHED) == 0;
        if (resource == resources_on_hand && remaining) {
            native_precache.completed = 0;
            native_precache.total = remaining;
            phase = NativePrecachePhase::loading;
            return 0;
        }
        phase = NativePrecachePhase::idle;
    }
    return precache_resources_original();
}

bool __cdecl precache_slice_expired() noexcept {
    if (!native_precache.started) {
        native_precache.started = true;
        return false;
    }
    // A second unprocessed node means the last item reached the original
    // RES_PRECACHED write. Nothing is borrowed from the engine between frames.
    ++native_precache.completed;
    native_precache.yielded = PrecacheClock::now() >= native_precache.deadline;
    return native_precache.yielded;
}

// HL10210 CL_PrecacheResources prologue, entering after the two loading UI
// calls. The continuation removes their 12 argument bytes. GameUI is updated
// at the frame boundary, before the native list traversal.
__declspec(naked) int __cdecl precache_resources_slice() {
    __asm {
        push ebp
        mov ebp, esp
        push ecx
        sub esp, 12
        jmp dword ptr [precache_after_loading_ui]
    }
}

// The preceding RES_PRECACHED check skips this site for completed entries.
// The early epilogue returns zero using the same saved registers and frame.
__declspec(naked) void precache_budget_thunk() {
    __asm {
        cmp byte ptr [slicing_precache], 0
        je load_resource
        push ecx
        push edx
        call precache_slice_expired
        pop edx
        pop ecx
        test al, al
        jnz yield_slice
        xorps xmm1, xmm1
    load_resource:
        mov eax, [esi+40h]
        cmp eax, 5
        jmp dword ptr [precache_loop_body]
    yield_slice:
        jmp dword ptr [precache_return_incomplete]
    }
}

void prepare_native_precache(const byte* model_call) {
    if (!manifest_network.state) return;
    // The catalog already verified this exact hw.dll and the model call at
    // 0x1a4662. Keep its shipped symbol data compatible with the new DLL.
    auto* const base = static_cast<byte*>(engine);
    if (model_call != base + 0x1a4662) return;
    auto* const precache = base + 0x1a44c0;
    auto* const batch = base + 0x1a62c0;
    auto* const batch_call = base + 0x1a645d;
    auto* const file_call = base + 0x1a4aec;
    auto* const ui_end = base + 0x1a44e1;
    auto* const loop = base + 0x1a456e;
    auto* const early_return = base + 0x1a4600;
    auto* const on_hand = reinterpret_cast<resource_t*>(base + 0x1257f64);
    auto* const file_check = base + 0x1c7d20;
    const std::array<byte*, 3> probes{base + 0x1a8e82, base + 0x1a8ea3, base + 0x1a8ec7};
    const byte prologue[]{0x55, 0x8b, 0xec, 0x51, 0x68};
    const byte ui_resume[]{0xf3, 0x0f, 0x10, 0x05};
    const byte remove_arguments[]{0x83, 0xc4, 0x0c};
    const byte check_result[]{0x85, 0xc0, 0x74, 0x0f};
    const byte epilogue[]{0x5f, 0x5e, 0x33, 0xc0, 0x5b, 0x8b, 0xe5, 0x5d, 0xc3};
    const byte check_resource[]{0x8a, 0x4e, 0x4c, 0x8b, 0xbe, 0x80, 0x00, 0x00, 0x00,
        0xf6, 0xc1, 0x10, 0x0f, 0x85, 0xb9, 0x01, 0x00, 0x00, 0x8b, 0x46, 0x40, 0x83, 0xf8, 0x05};
    DWORD on_hand_link{};
    std::memcpy(&on_hand_link, base + 0x1a4539, sizeof(on_hand_link));
    if (std::memcmp(precache, prologue, sizeof(prologue)) ||
        std::memcmp(ui_end, ui_resume, sizeof(ui_resume)) ||
        std::memcmp(ui_end + 8, remove_arguments, sizeof(remove_arguments)) ||
        std::memcmp(loop - 18, check_resource, sizeof(check_resource)) ||
        std::memcmp(early_return, epilogue, sizeof(epilogue)) ||
        on_hand_link != DWORD(&on_hand->pNext) ||
        !is_call_to(base + 0x1a8f8f, batch) || !is_call_to(batch_call, precache) || !is_call_to(file_call, precache) ||
        std::memcmp(batch_call + 5, check_result, sizeof(check_result)) ||
        std::memcmp(file_call + 5, check_result, sizeof(check_result))) return;

    auto* const file_dispatch = base + 0x1a8e62;
    auto* const file_return = base + 0x1a8f94;
    const byte file_cases[]{0x8b,0x46,0x40,0x83,0xf8,0x05,0x77,0x77};
    const byte cookie_check[]{0x8b,0x4d,0xfc,0x33,0xcd,0xe8,0x69,0x27,0x10,0,0x8b,0xe5,0x5d,0xc3};
    if (std::memcmp(file_dispatch, file_cases, sizeof(file_cases)) ||
        std::memcmp(file_return, cookie_check, sizeof(cookie_check)) ||
        base[0x1a8f7a] != 0x5f || base[0x1a8f7b] != 0x5e) return;
    for (const auto* probe : probes) if (!is_call_to(probe, file_check)) return;
    file_dispatch_body = file_dispatch + 6;
    file_cookie_return = file_return;
    const DWORD file_relative = DWORD(file_budget_thunk) - DWORD(file_dispatch) - 5;
    byte file_jump[]{0xe9, 0, 0, 0, 0, 0x90};
    std::memcpy(file_jump + 1, &file_relative, sizeof(file_relative));
    prepare_patch(file_dispatch, file_jump, sizeof(file_jump));
    native_file_check = reinterpret_cast<decltype(native_file_check)>(file_check);
    for (auto* probe : probes) {
        const DWORD relative = DWORD(timed_file_check) - DWORD(probe) - 5;
        prepare_patch(probe + 1, &relative, sizeof(relative));
    }
    precache_resources_original = reinterpret_cast<decltype(precache_resources_original)>(precache);
    batch_resource_request = reinterpret_cast<decltype(batch_resource_request)>(batch);
    resources_on_hand = on_hand;
    precache_after_loading_ui = ui_end;
    precache_loop_body = loop + 6;
    precache_return_incomplete = early_return;
    for (auto* site : {batch_call, file_call}) {
        const DWORD relative = DWORD(defer_native_precache) - DWORD(site) - 5;
        prepare_patch(site + 1, &relative, sizeof(relative));
    }
    const DWORD relative = DWORD(precache_budget_thunk) - DWORD(loop) - 5;
    byte jump[]{0xe9, 0, 0, 0, 0, 0x90};
    std::memcpy(jump + 1, &relative, sizeof(relative));
    prepare_patch(loop, jump, sizeof(jump));
}

void __cdecl send_before_packets(void* channel, int length, byte* data) {
    // Move one existing state-3 send past CL_ReadPackets while receiving v4.
    if (GetCurrentThreadId() == connection_owner_thread) {
        pending_manifest_send = 0;
        if (receiving && resource_sync::sync_manifest(manifest_version) &&
            channel == manifest_network.channel && !length && !data && manifest_network.loading() &&
            is_call_to(manifest_network.after_read, reinterpret_cast<void*>(send_after_packets))) {
            pending_manifest_send = connection_generation_value;
            return;
        }
    }
    manifest_network.transmit(channel, length, data);
}

void prepare_manifest_network() {
    ManifestNetwork bindings;
    byte *send{}, *post{}, *read{};
    try {
        function(bindings.transmit, "ManifestTransmit");
        function(bindings.check_prediction, "ManifestCheckPrediction");
        function(read, "ManifestReadPackets");
        global(bindings.channel, "ManifestNetchan");
        global(bindings.state, "client_state");
        global(bindings.uploading, "client_uploading");
        global(bindings.demo, "ManifestDemo");
        global(bindings.local_server, "ManifestLocalServer");
        send = static_cast<byte*>(resolve("ManifestState3Send", MH_GAMESYMBOL_KIND_PATCH));
        post = static_cast<byte*>(resolve("ManifestAfterRead", MH_GAMESYMBOL_KIND_PATCH));
    } catch (const std::runtime_error&) {
        // Older catalogs still carry the original transport.
        return;
    }
    if (!is_call_to(send, reinterpret_cast<void*>(bindings.transmit)) ||
        !is_call_to(post - 5, read) ||
        !is_call_to(post, reinterpret_cast<void*>(bindings.check_prediction))) return;
    const DWORD after = DWORD(send_after_packets) - DWORD(post) - 5;
    const DWORD before = DWORD(send_before_packets) - DWORD(send) - 5;
    prepare_patch(post + 1, &after, sizeof(after));
    prepare_patch(send + 1, &before, sizeof(before));
    bindings.after_read = post;
    manifest_network = bindings;
}

void update_tables() {
    if (!extended) return;
    for (const auto& patch : table_patches) {
        const auto base = patch.table == Table::models ? static_cast<void*>(models.data()) : sounds.data();
        api->WriteDWORD(patch.address, DWORD(base) + patch.offset);
    }
    api->WriteDWORD(sound_end_patch, DWORD(sounds.data() + sounds.size()));
    for (auto patch : model_limits) api->WriteDWORD(patch, DWORD(model_slots()));
}

void set_extension(bool active) {
    if (extended == active) return;
    extended = active;
    for (auto& patch : connection_patches) {
        auto& bytes = active ? patch.replacement : patch.original;
        api->WriteMemory(patch.address, bytes.data(), DWORD(bytes.size()));
    }
    if (active) {
        update_tables();
    } else {
        for (const auto& patch : table_patches) {
            const auto base = patch.table == Table::models ? static_cast<void*>(legacy_model_precache) : legacy_sound_precache;
            api->WriteDWORD(patch.address, DWORD(base) + patch.offset);
        }
        api->WriteDWORD(sound_end_patch, legacy_sound_end);
        for (auto patch : model_limits) api->WriteDWORD(patch, 512);
        api->WriteDWORD(consistency_table_patch, legacy_consistency_table);
        api->WriteMemory(consistency_bits_patch, &legacy_consistency_bits, 1);
    }
}

[[noreturn]] void malformed(const char* reason) {
    host_error("GoldCraft precache: %s", reason);
    // Host_Error longjmps out of the current frame. Never continue a parser
    // after a malformed resource even in a host with a different error policy.
    std::terminate();
}

void __cdecl start_download(const char* message, int upload) {
    // The lifecycle gate is explicitly for normal admission. Customization
    // uploads have their own native state machine and never wait here.
    if (upload == 0 && native_download_waiting)
        malformed("overlapping native download requests");
    if (upload == 0 && native_download_gate && native_download_gate()) {
        try { native_download_message = message ? message : ""; }
        catch (const std::bad_alloc&) { malformed("cannot retain native download request"); }
        native_download_has_message = message != nullptr;
        native_download_waiting = true;
        return;
    }
    if (!upload && native_precache.phase == NativePrecachePhase::arming &&
        !native_precache.fileSlices && can_slice_files() && !resources.empty() &&
        needed && needed->pNext == resources.front()) {
        run_file_slice(message);
        return;
    }
    start_download_original(message, upload);
}

int model_count() { return *original_model_count + (extended ? int(extra_models.size()) : 0); }
int owned_model_limit() { return extra_models.empty() ? *original_model_count : 1024 + int(extra_models.size()); }
int model_index(const model_t* model) {
    const auto address = reinterpret_cast<uintptr_t>(model);
    const auto first = reinterpret_cast<uintptr_t>(original_models);
    if (address >= first && address < first + sizeof(model_t) * *original_model_count &&
        (address - first) % sizeof(model_t) == 0) return int((address - first) / sizeof(model_t));
    const auto found = extra_model_indices.find(model);
    return found == extra_model_indices.end() ? -1 : 1024 + int(found->second);
}
model_t* model_at(int index) {
    if (index >= 0 && index < *original_model_count) return original_models + index;
    return index >= 1024 && size_t(index - 1024) < extra_models.size() ?
        &extra_models[index - 1024]->model : nullptr;
}
int model_capacity() { return extended ? int(model_slots()) : 512; }

uint32_t inspect_model_scan(uint64_t expected_generation, int index, model_t** brush) noexcept {
    const auto generation = connection_generation();
    if (brush) *brush = nullptr;
    if (!brush || !enabled || !generation || generation != expected_generation ||
        sound_query_retiring || receiving || index < 1 || index >= model_capacity())
        return GoldCraftModelScanStop;
    const auto* table = extended ? models.data() : legacy_model_precache;
    const auto* model = table ? table[index] : nullptr;
    if (!model) return GoldCraftModelScanStop;
    // Host 10210 CL_GetModelByIndex, RVA 1a2fa0: only states 1/2 load.
    // A new model's default type is brush, so it cannot classify a placeholder.
    if (model->needload == 1 || model->needload == 2) {
        if (extended && sync_verified && deferred_precache_name(model->name)) {
            ++model_scan_deferred;
            return GoldCraftModelScanSkip;
        }
        ++model_scan_native;
        return GoldCraftModelScanNative;
    }
    if (model->type != mod_brush) return GoldCraftModelScanSkip;
    *brush = table[index];
    ++model_scan_brushes;
    return GoldCraftModelScanBrush;
}

uint32_t inspect_sound_precache(uint64_t expected_generation, const char* name, uint32_t length) noexcept {
    // Check the owner before reading any engine or growable-table storage.
    const auto generation = connection_generation();
    if (!enabled || !generation || generation != expected_generation || sound_query_retiring || receiving ||
        !sound_connection_state || !sound_signon || !server_count ||
        *sound_connection_state != 5 || *sound_signon != 2 ||
        !name || !length || length >= sizeof(Sound::name) || std::memchr(name, 0, length))
        return 0;
    const auto* table = extended ? sounds.data() : legacy_sound_precache;
    const auto count = extended ? sounds.size() : size_t{512};
    if (!table) return 0;
    // Cold O(active sound slots), no persistent name cache or borrowed pointer.
    // Known owners outside the current signon table cannot satisfy this query.
    for (size_t i = 0; i < count; ++i) {
        const auto* sound = table[i];
        if (!sound || sound->servercount != *server_count || sound->name[length] != 0 ||
            std::memcmp(sound->name, name, length)) continue;
        const uint32_t result = GoldCraftSoundSignonRegistered |
            (sound->cache.data ? uint32_t{GoldCraftSoundPcmResident} : uint32_t{0});
        return connection_generation() == generation ? result : 0;
    }
    return 0;
}

CRC* model_crc(model_t* model) {
    const int index = model_index(model);
    if (index < 0) malformed("unregistered model cache object");
    return index < 1024 ? original_crcs + index : &extra_models[index - 1024]->crc;
}

bool reusable_model_slot(const model_t& model) noexcept {
    return model.needload == 2 && model.type != mod_studio && model.type != mod_alias;
}

model_t* __cdecl find_model(int crc, const char* name) {
    if (!extended) return find_model_original(crc, name);
    if (!name || !*name || std::strlen(name) >= sizeof(model_t::name))
        malformed("invalid model name");
    std::string key(name);
    for (auto& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
    const auto known = models_by_name.find(key);
    if (known != models_by_name.end()) return known->second;
    const int original_count = *original_model_count;
    bool reusable = false;
    for (int i = 0; i < original_count; ++i) {
        const auto& model = original_models[i];
        if (!_stricmp(model.name, name)) return models_by_name[key] = original_models + i;
        reusable |= reusable_model_slot(model);
    }
    // hw 10210 Mod_FindName prefers a non-Studio/alias slot at capacity.
    // Its fallback renames a Studio/alias slot without releasing its cache.
    // Keep that owner's name and let the existing extension hold the new one.
    if (original_count < 1024 || reusable) {
        // Remove the old key if Mod_FindName reuses an original cache object.
        auto* result = find_model_original(crc, name);
        // Native Mod_FindName changes the recycled slot's name and CRC. A
        // subsequent sprite or Studio load leaves its old BSP fields intact.
        result->numsurfaces = 0;
        result->surfaces = nullptr;
        for (auto it = models_by_name.begin(); it != models_by_name.end(); )
            if (it->second == result) it = models_by_name.erase(it); else ++it;
        return models_by_name[key] = result;
    }

    // Cache owns a pointer to cache_user_t, so moving vector<Model> is invalid.
    // The vector owns separately allocated, stable objects instead.
    Model* entry = nullptr;
    while (!reusable_models.empty() && !entry) {
        auto* candidate = reusable_models.back(); reusable_models.pop_back();
        if (reusable_model_slot(candidate->model)) entry = candidate;
    }
    if (!entry) {
        auto value = std::make_unique<Model>();
        entry = value.get();
        extra_model_indices.emplace(&entry->model, unsigned(extra_models.size()));
        extra_models.push_back(std::move(value));
    }
    std::string old_key(entry->model.name);
    for (auto& c : old_key) c = char(std::tolower(static_cast<unsigned char>(c)));
    models_by_name.erase(old_key);
    *entry = Model{};
    entry->crc.enabled = crc;
    std::strcpy(entry->model.name, name);
    entry->model.needload = 1;
    return models_by_name[key] = &entry->model;
}

void __cdecl need_crc(const char* name, int required) {
    if (!extended) { need_crc_original(name, required); return; }
    model_crc(find_model(0, name))->enabled = required;
}
int __cdecl validate_crc(const char* name, unsigned value) {
    if (!extended) return validate_crc_original(name, value);
    auto* crc = model_crc(find_model(1, name));
    if (crc->checked) return crc->initial == value;
    crc->checked = 1; crc->initial = value;
    return 1;
}

unsigned __cdecl crc_operand(model_t* model) {
    // Mod_LoadModel's native CRC and altered-model checks stay intact. Its
    // indexed operand now names the stable record associated with this model.
    return (DWORD(model_crc(model)) - DWORD(original_crcs)) / sizeof(unsigned);
}
void* crc_resume = nullptr;
__declspec(naked) void crc_thunk() {
    __asm {
        push ecx
        push edx
        push edi
        call crc_operand
        add esp, 4
        pop edx
        pop ecx
        jmp dword ptr [crc_resume]
    }
}

cache_user_t* __cdecl skin_cache(model_t* model, unsigned skin) {
    if (model_index(model) < 0 || skin >= 32) malformed("invalid Studio skin cache index");
    auto& entry = skin_caches[model];
    if (!entry) entry = std::make_unique<std::array<cache_user_t, 32>>();
    return &(*entry)[skin];
}
void* skin_resume = nullptr;
__declspec(naked) void skin_thunk() {
    __asm {
        push ecx
        push edx
        push ebx
        push dword ptr [ebp-13Ch]
        call skin_cache
        add esp, 8
        mov esi, eax
        pop edx
        pop ecx
        jmp dword ptr [skin_resume]
    }
}

void clear_brush_bindings(model_t& model) noexcept {
    // Mod_FindName can reuse this brush slot without clearing its fields.
    // Studio treats submodels as sequence caches and texinfo as a model.
    model.numsubmodels = 0;
    model.submodels = nullptr;
    model.numtexinfo = 0;
    model.texinfo = nullptr;
    model.numsurfaces = 0;
    model.surfaces = nullptr;
}

void __cdecl clear_models() {
    models_by_name.clear();
    reusable_models.clear();
    for (auto& [model, skins] : skin_caches)
        for (auto& cache : *skins) if (cache.data) cache_free(&cache);
    skin_caches.clear();
    for (auto& entry : extra_models) {
        auto& model = entry->model;
        if (model.type == mod_alias || model.needload == 3) continue;
        if (model.needload != 2) {
            if (model.type == mod_brush) {
                for (int i = 0; i < model.numsurfaces; ++i) {
                    // Host 10210 uses a 108-byte surface and a list at +92.
                    auto* list = reinterpret_cast<GLuint*>(reinterpret_cast<byte*>(model.surfaces) + i * 108 + 92);
                    if (*list) { glDeleteLists(*list, 1); *list = 0; }
                }
            }
            model.needload = 2;
        }
        if (model.type == mod_brush) clear_brush_bindings(model);
        if (model.type == mod_sprite) model.cache.data = nullptr;
        if (reusable_model_slot(model)) reusable_models.push_back(entry.get());
        std::string key(model.name);
        for (auto& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
        models_by_name.emplace(std::move(key), &model);
    }
    for (const auto& entry : extra_models) {
        std::string key(entry->model.name);
        for (auto& c : key) c = char(std::tolower(static_cast<unsigned char>(c)));
        models_by_name[key] = &entry->model;
    }
    // Host 10210 Mod_ClearAll (RVA 0x23e500) walks these fields on
    // loaded sprites and Studio models too. Retire BSP references that
    // survived native slot reuse, including before extension negotiation.
    const auto native_models = std::span(original_models, static_cast<std::size_t>(*original_model_count));
    for (auto& model : native_models) {
        if (model.type != mod_brush && model.numsurfaces != 0) {
            model.numsurfaces = 0;
            model.surfaces = nullptr;
        }
    }
    clear_models_original();
    // Host_ClearMemory releases the old map hunk after Mod_ClearAll returns.
    // Keep the brush fields intact until the native GL-list cleanup has used them.
    for (auto& model : native_models) {
        if (model.type == mod_brush && model.needload == 2) clear_brush_bindings(model);
    }
}

Sound* __cdecl find_sound(const char* name, int* cached) {
    if (!extended) return find_sound_original(name, cached);
    if (!name || std::strlen(name) >= 64) malformed("invalid sound name");
    if (sound_cache_epoch != *server_count) {
        sound_cache_epoch = *server_count;
        sounds_by_name.clear(); reusable_sounds.clear();
        for (int i = 0; i < *original_sound_count; ++i)
            sounds_by_name[(*original_sounds)[i].name] = *original_sounds + i;
        for (const auto& entry : extra_sounds) {
            sounds_by_name[entry->name] = entry.get();
            if (entry->servercount > 0 && entry->servercount != sound_cache_epoch)
                reusable_sounds.push_back(entry.get());
        }
    }
    const auto known = sounds_by_name.find(name);
    if (known != sounds_by_name.end()) {
        auto* sound = known->second;
        if (cached) *cached = cache_check(&sound->cache) != nullptr;
        if (sound->servercount > 0) sound->servercount = *server_count;
        return sound;
    }
    bool reusable = false;
    for (int i = 0; i < *original_sound_count; ++i) {
        const auto& sound = (*original_sounds)[i];
        if (!std::strcmp(sound.name, name)) return find_sound_original(name, cached);
        reusable |= sound.servercount > 0 && sound.servercount != *server_count;
    }
    Sound* spare = nullptr;
    while (!reusable_sounds.empty() && !spare) {
        auto* candidate = reusable_sounds.back(); reusable_sounds.pop_back();
        if (candidate->servercount > 0 && candidate->servercount != *server_count) spare = candidate;
    }
    if (*original_sound_count < 1024 || reusable) {
        auto* result = find_sound_original(name, cached);
        for (auto it = sounds_by_name.begin(); it != sounds_by_name.end(); )
            if (it->second == result) it = sounds_by_name.erase(it); else ++it;
        return sounds_by_name[name] = result;
    }
    if (!spare) {
        auto value = std::make_unique<Sound>(); spare = value.get();
        extra_sounds.push_back(std::move(value));
    }
    if (cache_check(&spare->cache)) cache_free(&spare->cache);
    sounds_by_name.erase(spare->name);
    *spare = Sound{};
    std::strcpy(spare->name, name);
    spare->servercount = *server_count;
    if (cached) *cached = 0;
    return sounds_by_name[name] = spare;
}

model_t* __cdecl bind_lazy_model(int crc, const char* name) {
    auto* model = find_model(crc, name);
    // Both precache branches store this pointer in the current network table.
    // State 1 keeps native first-use loading and prevents recycling the slot.
    if (extended && model && model->needload == 2) model->needload = 1;
    return model;
}

// Host hw.dll 10210 (identity in precache_10210.json), precache loop at RVA
// 0x1a462b: when fs_lazy_precache is set, a non-map model is only registered
// with Mod_FindName(1, name) instead of Mod_ForName(name, 0, 1), and
// CL_GetModelByIndex (RVA 0x1a2fa0) loads an entry whose needload is 1 or 2
// on its first use. This replaces that one CALL and takes the same native
// lazy branch per name. It is a host loading policy, not CSOL behaviour.
// Only an admission whose whole manifest was SHA-verified defers: the model
// CRC that the eager branch records for Mod_ValidateCRC is not taken here.
model_t* __cdecl precache_model(const char* name, int crash, int crc) {
    if (extended && sync_verified && lazy_players && lazy_players->value != 0.f &&
        name && deferred_precache_name(name)) {
        ++deferred_models;
        return bind_lazy_model(1, name);
    }
    return precache_for_name(name, crash, crc);
}

model_t* __cdecl model_for_index(int index) {
    if (!extended) return model_for_index_original(index);
    if (index < 0 || size_t(index) >= model_slots()) return nullptr;
    if (unsigned(index) >= precache::media_escape) { ++high_model_lookups; last_model_lookup = unsigned(index); }
    return model_for_index_original(index);
}

unsigned read_media_short() {
    std::uint32_t index = 0;
    if (!precache::read_media_index(read_short, read_long, [] { return *bad_read != 0; }, extended, index))
        malformed("invalid or truncated 32-bit media index");
    return index;
}

int __cdecl read_brass_model() {
    if (!extended) return client_read_short();
    std::uint32_t index = 0;
    if (!precache::read_media_index(client_read_short, client_read_long,
        [] { return *client_bad_read != 0; }, extended, index) || index >= model_slots())
        malformed("invalid Brass model index");
    ++brass_reads;
    if (index >= precache::media_escape) ++high_brass_reads;
    last_brass_model = index;
    brass_observations.push_back({index, models[index] ? models[index]->name : ""});
    if (brass_observations.size() > 32) brass_observations.pop_front();
    return int(index);
}

int __cdecl read_model_index() {
    const auto index = read_media_short();
    if (index >= model_slots()) malformed("model index outside received manifest");
    last_model_read = index;
    if (index >= precache::media_escape) ++high_model_reads;
    return int(index);
}

unsigned __cdecl read_sound_index(int bits, unsigned flags) {
    unsigned index = read_bits(bits);
    if (extended && bits == 16 && index == precache::media_escape) index = read_bits(32);
    if (*bad_read || index > precache::max_media_index || (!(flags & 16) && index >= sounds.size()))
        malformed("sound index outside received manifest");
    last_sound_read = index;
    if (index >= precache::media_escape) ++high_sound_reads;
    if (!(flags & 16) && index >= precache::media_escape) {
        sound_observations.push_back({index, false, sounds[index] ? sounds[index]->name : ""});
        if (sound_observations.size() > 16) sound_observations.pop_front();
    }
    return index;
}

__declspec(naked) void sound_index_thunk() {
    __asm {
        push ebx // CL_Parse_Sound's flags, verified for10210
        push dword ptr [esp+8]
        call read_sound_index
        add esp, 8
        ret
    }
}

int __cdecl read_static_sound_index() {
    const unsigned index = read_media_short();
    // Flags follow volume, attenuation, entity(short) and pitch. Peek only after
    // verifying the remaining byte count; entity IDs stay16-bit.
    struct Message { const char* name; unsigned flags; byte* data; int maximum, size; };
    const auto* message = static_cast<const Message*>(net_message);
    if (*read_count < 0 || message->size - *read_count < 6) malformed("truncated static sound");
    if (!(message->data[*read_count + 5] & 16) && index >= sounds.size())
        malformed("static sound index outside received manifest");
    last_sound_read = index;
    if (index >= precache::media_escape) ++high_sound_reads;
    if (!(message->data[*read_count + 5] & 16) && index >= precache::media_escape) {
        sound_observations.push_back({index, true, sounds[index] ? sounds[index]->name : ""});
        if (sound_observations.size() > 16) sound_observations.pop_front();
    }
    return int(index);
}

void __cdecl parse_static_entity() {
    cl_entity_t entity{};
    auto& state = entity.curstate;
    state.modelindex = read_model_index();
    state.sequence = read_byte(); state.frame = float(read_byte());
    state.colormap = static_cast<unsigned short>(read_short()); state.skin = read_byte();
    for (int i = 0; i < 3; ++i) {
        entity.origin[i] = state.origin[i] = read_coord(net_message);
        entity.angles[i] = state.angles[i] = float(read_byte()) * (360.f / 256.f);
    }
    state.rendermode = read_byte();
    if (state.rendermode) {
        state.renderamt = read_byte();
        state.rendercolor.r = byte(read_byte()); state.rendercolor.g = byte(read_byte());
        state.rendercolor.b = byte(read_byte()); state.renderfx = read_byte();
    }
    if (*bad_read) malformed("truncated static entity");
    entity.model = model_for_index(state.modelindex);
    if (!entity.model) malformed("static entity model not loaded");
    entity.baseline = entity.prevstate = entity.curstate;
    static_entities.push_back(entity);
}

void reset_client(bool retire = true) {
    if (retire) retire_connection();
    native_download_waiting = native_download_has_message = false;
    native_download_message.clear();
    if (sync_callbacks.cancel) sync_callbacks.cancel();
    sync_resources.clear(); manifest_generation = 0; manifest_version = 0; sync_waiting = false;
    incoming_table.records.clear();
    incoming_table.generation = 0;
    reused_records = 0;
    manifest_ack_sends = 0;
    sync_verified = false; deferred_models = 0;
    model_scan_deferred = model_scan_brushes = model_scan_native = 0;
    if (reset_observer) reset_observer();
    set_extension(false);
    resources.clear(); checks.clear();
    static_entities.clear();
    sound_observations.clear();
    brass_observations.clear();
    brass_reads = high_brass_reads = last_brass_model = 0;
    high_model_reads = high_sound_reads = high_model_lookups = 0;
    last_model_read = last_sound_read = last_model_lookup = 0;
    manifest_next = manifest_total = 0; receiving = legacy_manifest_received = false;
    models.assign(513, nullptr);
    sounds.assign(512, nullptr);
    *consistency_count = *force_consistency = 0;
    ++resets;
    // A nested clear inside the pre-original retirement observer must not
    // reopen admission while the outer original still owns its old tables.
    sound_query_retiring = precache_retired_dispatching;
}
int __cdecl clear_client() {
    // Authority retires before an original callback can reenter or longjmp.
    // Resource tables still remain valid until the original has released them.
    retire_connection();
    // The engine must release the old connection while its tables are valid.
    const int result = clear_client_original();
    if (clear_state_observer) clear_state_observer();
    reset_client(false);
    return result;
}
void __cdecl disconnect() {
    committed_table = {};
    retire_connection();
    disconnect_original();
    reset_client(false);
}

void parse_consistency() {
    *force_consistency = read_bits(1) != 0;
    checks.clear();
    unsigned previous = 0, cleared = 0;
    if (*force_consistency) while (read_bits(1)) {
        const auto index = read_bits(1) ? previous + read_bits(5) : read_bits(extended ? 32 : 10);
        if (*bad_read || index < previous || index >= resources.size()) malformed("invalid consistency resource index");
        for (; cleared < index; ++cleared)
            if ((checks.empty() || checks.back().resource != resources[cleared]) &&
                std::strstr(resources[cleared]->szFileName, "models/")) need_crc(resources[cleared]->szFileName, 0);
        auto* resource = resources[index];
        if (std::strstr(resource->szFileName, "models/")) need_crc(resource->szFileName, 1);
        Consistency record;
        record.resource = resource;
        record.sound = resource->type == t_sound;
        record.resource_index = int(index);
        const std::array<byte, 32> zero{};
        if (resource->type == t_model && std::memcmp(resource->rguc_reserved, zero.data(), zero.size())) {
            unmunge(resource->rguc_reserved, 32, *server_count);
            record.check_type = resource->rguc_reserved[0];
            if (record.check_type > 3) malformed("unknown consistency type");
        }
        checks.push_back(record);
        previous = index;
    }
    if (*bad_read) malformed("truncated consistency list");
    // The sender iterates records without moving them; its original digest,
    // Studio bounds and altered-model validation paths are retained.
    *consistency_count = int(checks.size());
    api->WriteDWORD(consistency_table_patch, DWORD(checks.data()) + offsetof(Consistency, sound));
    byte bits = extended ? 32 : 12;
    api->WriteMemory(consistency_bits_patch, &bits, 1);
}

void __cdecl parse_resources() {
    const int saved_read = *read_count;
    const int saved_bad_read = *bad_read;
    start_bits(net_message);
    unsigned count = read_bits(12);
    unsigned total = count, first = 0;
    unsigned version = precache::version;
    std::uint64_t generation{};
    bool is_extended = false;
    if (count == precache::marker) {
        is_extended = read_bits(32) == precache::magic;
        if (is_extended) {
            if (legacy_manifest_received) malformed("mixed resource formats");
            version = read_bits(8);
            if (!resource_sync::supported_manifest(version)) malformed("unsupported manifest version");
            if (!client_media_enabled) malformed("extended manifest requires the matched client media parser");
            total = read_bits(32); first = read_bits(32); count = read_bits(16);
            if (resource_sync::sync_manifest(version)) {
                const auto low = read_bits(32), high = read_bits(32);
                generation = std::uint64_t(low) | (std::uint64_t(high) << 32);
                if (!generation || total > resource_sync::max_records || !sync_callbacks.available || !sync_callbacks.available() ||
                    !sync_callbacks.begin || !sync_callbacks.cancel)
                    malformed("resource update capability is unavailable");
            }
            precache::ManifestChunk chunk{total, first, count};
            if (!chunk.valid(manifest_next) || (receiving && (total != manifest_total ||
                version != manifest_version || generation != manifest_generation)))
                malformed("out-of-order resource manifest");
        }
    }
    if (!is_extended) {
        if (extended || receiving) malformed("mixed resource formats");
        // Including the valid legacy count4095: replay from the exact original
        // position using the engine's resource, download and consistency code.
        end_bits(net_message);
        *read_count = saved_read; *bad_read = saved_bad_read;
        parse_resources_original();
        manifest_total = count;
        legacy_manifest_received = true;
        ++manifests;
        return;
    }
    if (!first) {
        if (!resources.empty()) malformed("duplicate resource manifest");
        set_extension(true); manifest_total = total; receiving = true;
        manifest_version = version; manifest_generation = generation; sync_resources.clear();
        if (version == resource_sync::delta_version) {
            resource_sync::Digest base{};
            read_data(base.data(), int(base.size()));
            read_data(target_digest.data(), int(target_digest.size()));
            if (*bad_read || !committed_table.generation || generation - committed_table.generation != 1 ||
                committed_table.digest != base) malformed("resource manifest baseline mismatch");
        }
        if (resource_sync::sync_manifest(version)) {
            incoming_table.records.clear();
            incoming_table.records.reserve(total);
            sync_resources.reserve(total);
        }
    } else if (!extended || !is_extended) malformed("mixed resource formats");

    size_t model_size = model_slots(), sound_size = sounds.size();
    for (unsigned i = 0; i < count; ++i) {
        resource_t record{};
        const resource_sync::ManifestRecord* base = nullptr;
        if (version == resource_sync::delta_version && read_bits(1)) {
            const unsigned ordinal = read_bits(16);
            if (*bad_read || ordinal >= committed_table.records.size()) malformed("bad resource reference");
            base = &committed_table.records[ordinal];
            ++reused_records;
        }
        record.type = static_cast<resourcetype_t>(base ? base->type : read_bits(4));
        const char* name = base ? base->name : read_string();
        if (!name || !*name || std::strlen(name) >= sizeof(record.szFileName)) malformed("invalid resource name");
        std::strcpy(record.szFileName, name);
        const auto index = read_bits(32);
        if (index > 0x7fffffff || record.type > t_eventscript) malformed("invalid resource type or index");
        if ((record.type == t_model || record.type == t_sound) && index > precache::max_media_index)
            malformed("media index exceeds32-bit engine API range");
        if (record.type == t_eventscript && index >= 256) malformed("event index exceeds engine range");
        if (record.type == t_decal && index >= 512) malformed("decal index exceeds engine range");
        record.nIndex = int(index);
        record.nDownloadSize = int(base ? (std::min)(base->size, 0xffffffu) : read_bits(24));
        const unsigned flags = base ? base->flags : read_bits(3);
        record.ucFlags = static_cast<byte>(flags & ~RES_WASMISSING);
        if (base) {
            std::memcpy(record.rgucMD5_hash, base->md5, sizeof(base->md5));
            std::memcpy(record.rguc_reserved, base->reserved, sizeof(base->reserved));
        } else {
            if (record.ucFlags & RES_CUSTOM) read_data(record.rgucMD5_hash, 16);
            if (read_bits(1)) read_data(record.rguc_reserved, 32);
        }
        if (resource_sync::sync_manifest(version)) {
            resource_sync::Entry expected;
            expected.required = (base ? base->required : read_bits(1)) != 0;
            if (expected.required) {
                expected.size = base ? base->size : read_bits(32);
                if (base) expected.sha256 = base->digest;
                else read_data(expected.sha256.data(), int(expected.sha256.size()));
                if (!expected.size || expected.size > resource_sync::max_file_size ||
                    (std::min)(expected.size, 0xffffffu) != unsigned(record.nDownloadSize) ||
                    (record.ucFlags & RES_CUSTOM) || record.szFileName[0] == '*' || record.szFileName[0] == '!' ||
                    !(record.type == t_sound || record.type == t_model || record.type == t_generic || record.type == t_eventscript)) {
                    gEngfuncs.Con_Printf("GoldCraft resource entry rejected: ordinal=%u name=%s type=%d flags=%u wire=%u full=%u\n",
                        first+i, record.szFileName, int(record.type), unsigned(record.ucFlags),
                        unsigned(record.nDownloadSize), expected.size);
                    malformed("invalid resource update entry");
                }
                // MSG_WriteBits saturates the ordinary 24-bit length. v4's full
                // length also feeds the original downloader's progress input.
                record.nDownloadSize = int(expected.size);
                sync_resources.push_back({std::string(record.type == t_sound ? "sound/" : "") + record.szFileName, expected});
            }
            incoming_table.records.push_back(resource_sync::ManifestRecord::capture(record, expected, flags));
        }
        if (*bad_read) malformed("truncated resource entry");
        if (record.type == t_model) model_size = std::max(model_size, size_t(index) + 1);
        if (record.type == t_sound) sound_size = std::max(sound_size, size_t(index) + 1);
        auto* resource = static_cast<resource_t*>(zero_alloc(sizeof(resource_t)));
        if (!resource) malformed("resource allocation failed");
        *resource = record;
        // Allocate with the engine's allocator: its normal downloader and list
        // cleanup own these nodes, including failed connection teardown.
        if (!needed->pPrev || !needed->pNext) malformed("uninitialized resource list");
        resource->pPrev = needed->pPrev;
        resource->pNext = needed;
        needed->pPrev->pNext = resource;
        needed->pPrev = resource;
        resources.push_back(resource);
    }
    if (model_size != model_slots() || sound_size != sounds.size()) {
        const char* allocation_error = nullptr;
        try { models.resize(model_size + 1); sounds.resize(sound_size); }
        catch (const std::bad_alloc&) { allocation_error = "insufficient memory for media tables"; }
        catch (const std::length_error&) { allocation_error = "media tables exceed process address space"; }
        // The first resize can succeed before the second fails. Restore every
        // engine operand even on that path before Host_Error clears the client.
        update_tables();
        if (allocation_error) malformed(allocation_error);
    }
    manifest_next = first + count;
    if (manifest_next == total && resource_sync::sync_manifest(version)) {
        const bool sealed = incoming_table.seal(generation);
        if (version == resource_sync::delta_version && (!sealed || incoming_table.digest != target_digest))
            malformed("resource manifest digest mismatch");
    }
    if (manifest_next == total) parse_consistency();
    end_bits(net_message);
    if (*bad_read) malformed("truncated resource manifest");
    if (manifest_next != total) return;
    receiving = false; ++manifests;
    if (resource_sync::sync_manifest(version)) {
        sync_waiting = true;
        if (const auto* error = sync_callbacks.begin(manifest_generation, sync_resources)) malformed(error);
        return;
    }
    loading_text("#GameUI_VerifyingResources");
    start_download("Verifying and downloading resources...\n", 0);
}

void stats() {
    gEngfuncs.Con_Printf("GoldCraft precache v%u: extended=%d receiving=%d resources=%u/%u models=%u sounds=%u cached_models=%d cached_sounds=%u consistency=%u manifests=%u resets=%u\n",
        precache::version, extended, receiving, unsigned(resources.size()), manifest_total, unsigned(model_slots()), unsigned(sounds.size()),
        model_count(), unsigned(*original_sound_count + extra_sounds.size()), unsigned(checks.size()), manifests, resets);
}

void jump_patch(const char* name, void* target, unsigned size, void*& resume) {
    auto* address = static_cast<byte*>(resolve(name, MH_GAMESYMBOL_KIND_PATCH));
    resume = address + size;
    std::vector<byte> code(size, 0x90);
    code[0] = 0xe9;
    const auto relative = DWORD(target) - DWORD(address) - 5;
    std::memcpy(code.data() + 1, &relative, 4);
    prepare_patch(address, code.data(), unsigned(code.size()));
}
}

void set_reset_observer(void (*callback)()) { reset_observer = callback; }
std::uint64_t connection_generation() noexcept {
    return connection_hooks_ready && connection_owner_thread == GetCurrentThreadId() ?
        connection_generation_value : 0;
}
ManifestProgress manifest_progress() noexcept {
    if (!receiving || sound_query_retiring || !resource_sync::sync_manifest(manifest_version) ||
        !manifest_next || manifest_next >= manifest_total) return {};
    const auto connection = connection_generation();
    return connection ? ManifestProgress{connection, manifest_next, manifest_total} : ManifestProgress{};
}
void invalidate_connection_observer() noexcept {
    connection_hooks_ready = false;
    connection_generation_value = 0;
    native_precache = {};
    slicing_precache = slicing_file_checks = false;
}
void set_clear_state_observer(void (*callback)()) { clear_state_observer = callback; }

bool install(metahook_api_t* value) {
    if (enabled) return true;
    api = value; engine = api->GetEngineBase();
    uint64_t crc = 0;
    const auto identity_status = api->GetModuleCRC64(engine, &crc);
    if (identity_status != MH_GAMESYMBOL_OK || crc != 0x6ef7192cd8254e2dULL) {
        install_failure = std::string("engine identity: ") + api->GetGameSymbolStatusString(identity_status) +
            ", CRC64=" + std::to_string(crc);
        return false;
    }
    // Resolve everything before touching the engine. The catalog build also
    // checks the exact SHA256 and original operand bytes against the copy.
    try {
        global(original_models, "mod_known"); global(original_crcs, "mod_crc");
        global(original_model_count, "mod_numknown"); global(original_sounds, "known_sfx");
        global(original_sound_count, "num_sfx"); global(server_count, "servercount");
        global(consistency_count, "consistency_count"); global(force_consistency, "force_consistency");
        global(read_count, "msg_readcount"); global(bad_read, "msg_badread");
        global(needed, "resourcesneeded"); global(net_message, "net_message");
        function(start_bits, "MSG_StartBitReading"); function(end_bits, "MSG_EndBitReading");
        function(read_bits, "MSG_ReadBits"); function(read_string, "MSG_ReadBitString");
        function(read_short, "MSG_ReadShort"); function(read_long, "MSG_ReadLong");
        function(read_byte, "MSG_ReadByte"); function(read_coord, "MSG_ReadCoord");
        function(read_data, "MSG_ReadBitData"); function(zero_alloc, "Mem_ZeroMalloc");
        function(unmunge, "COM_UnMunge"); function(loading_text, "LoadingText");
        function(start_download_original, "CL_StartResourceDownloading"); function(host_error, "Host_Error");
        function(cache_check, "Cache_Check"); function(cache_free, "Cache_Free");
        function(load_model, "Mod_LoadModel");
        const auto old_models = resolve("model_precache", MH_GAMESYMBOL_KIND_GLOBAL);
        const auto old_sounds = resolve("sound_precache", MH_GAMESYMBOL_KIND_GLOBAL);
        legacy_model_precache = static_cast<model_t**>(old_models);
        legacy_sound_precache = static_cast<Sound**>(old_sounds);
        for (const auto& patch : patches) {
            auto* address = resolve(patch.name, MH_GAMESYMBOL_KIND_PATCH);
            const DWORD expected = DWORD(patch.table == Table::models ? old_models : old_sounds) + patch.offset;
            if (*static_cast<DWORD*>(address) != expected) throw std::runtime_error(std::string("changed operand: ") + patch.name);
            table_patches.push_back({address, patch.table, patch.offset});
        }
        sound_end_patch = resolve("sound_end", MH_GAMESYMBOL_KIND_PATCH);
        consistency_table_patch = resolve("consistency_send_table", MH_GAMESYMBOL_KIND_PATCH);
        consistency_bits_patch = resolve("consistency_send_bits", MH_GAMESYMBOL_KIND_PATCH);
        legacy_sound_end = *static_cast<DWORD*>(sound_end_patch);
        legacy_consistency_table = *static_cast<DWORD*>(consistency_table_patch);
        legacy_consistency_bits = *static_cast<byte*>(consistency_bits_patch);
        for (unsigned i = 0; i < model_limits.size(); ++i) {
            const auto name = "model_limit_" + std::to_string(i);
            model_limits[i] = resolve(name.c_str(), MH_GAMESYMBOL_KIND_PATCH);
            if (*static_cast<DWORD*>(model_limits[i]) != 512) throw std::runtime_error("changed model limit operand");
        }
        for (const auto name : {"CL_ModelForIndex", "CL_ParseResourceList", "CL_ClearState", "CL_Disconnect",
            "Mod_FindName", "Mod_ClearAll", "Mod_NeedCRC", "Mod_ValidateCRC", "S_FindName"})
            resolve(name, MH_GAMESYMBOL_KIND_FUNCTION);
        resolve("model_crc_operand", MH_GAMESYMBOL_KIND_PATCH);
        resolve("studio_skin_operand", MH_GAMESYMBOL_KIND_PATCH);
        // Each entry is a reviewed CALL of a media reader, never an entity ID,
        // decal ID, coordinate or duration. Validate all before patching any.
#define GC_MODEL_READ(name) {name, reinterpret_cast<void*>(read_model_index), reinterpret_cast<void*>(read_short)},
#define GC_SOUND_READ(name) {name, reinterpret_cast<void*>(sound_index_thunk), reinterpret_cast<void*>(read_bits)},
#define GC_STATIC_SOUND_READ(name) {name, reinterpret_cast<void*>(read_static_sound_index), reinterpret_cast<void*>(read_short)},
        struct WireCall { const char* name; void* replacement; void* original; };
        const WireCall calls[] = {
#include "precache_wire_patches.inc"
        };
#undef GC_MODEL_READ
#undef GC_SOUND_READ
#undef GC_STATIC_SOUND_READ
        for (const auto& call : calls) {
            auto* address = static_cast<byte*>(resolve(call.name, MH_GAMESYMBOL_KIND_PATCH));
            if (*address != 0xe8 || address + 5 + *reinterpret_cast<int*>(address + 1) != call.original)
                throw std::runtime_error(std::string("changed media reader: ") + call.name);
            wire_calls.emplace_back(address, call.replacement);
        }
        // push 1; push 0; push esi; call Mod_ForName, fifteen bytes after the
        // sibling lazy branch's call Mod_FindName. Check both before patching.
        auto* precache_call = static_cast<byte*>(resolve("precache_model_call", MH_GAMESYMBOL_KIND_PATCH));
        auto* lazy_call = precache_call - 15;
        const byte precache_arguments[] = {0x6a, 0x01, 0x6a, 0x00, 0x56};
        if (*precache_call != 0xe8 || std::memcmp(precache_call - 5, precache_arguments, 5) != 0 ||
            *lazy_call != 0xe8 || lazy_call + 5 + *reinterpret_cast<int*>(lazy_call + 1) !=
                resolve("Mod_FindName", MH_GAMESYMBOL_KIND_FUNCTION))
            throw std::runtime_error("changed precache model CALL");
        precache_for_name = reinterpret_cast<decltype(precache_for_name)>(
            precache_call + 5 + *reinterpret_cast<int*>(precache_call + 1));
        wire_calls.emplace_back(precache_call, reinterpret_cast<void*>(precache_model));
        wire_calls.emplace_back(lazy_call, reinterpret_cast<void*>(bind_lazy_model));
        static_parser_slot = resolve("static_parser_slot", MH_GAMESYMBOL_KIND_PATCH);
        if (*static_cast<void**>(static_parser_slot) != resolve("CL_ParseStatic", MH_GAMESYMBOL_KIND_FUNCTION))
            throw std::runtime_error("changed static entity parser");
        prepare_manifest_network();
        prepare_native_precache(precache_call);
        std::memcpy(models.data(), old_models, model_slots() * sizeof(model_t*));
        std::memcpy(sounds.data(), old_sounds, sounds.size() * sizeof(Sound*));
    } catch (const std::exception& error) {
        table_patches.clear();
        wire_calls.clear();
        install_failure = error.what();
        OutputDebugStringA(error.what());
        return false;
    }
    for (const auto& call : wire_calls) {
        const DWORD relative = DWORD(call.second) - DWORD(call.first) - 5;
        prepare_patch(static_cast<byte*>(call.first) + 1, &relative, sizeof(relative));
    }
    const DWORD static_parser = DWORD(parse_static_entity);
    prepare_patch(static_parser_slot, &static_parser, sizeof(static_parser));
    jump_patch("model_crc_operand", crc_thunk, 28, crc_resume);
    jump_patch("studio_skin_operand", skin_thunk, 52, skin_resume);
    hook("Mod_FindName", find_model, find_model_original);
    hook("Mod_ClearAll", clear_models, clear_models_original);
    hook("Mod_LoadModel", timed_load_model, load_model);
    hook("CL_StartResourceDownloading", start_download, start_download_original);
    hook("S_FindName", find_sound, find_sound_original);
    if (!hook("CL_ClearState", clear_client, clear_client_original) ||
        !hook("CL_Disconnect", disconnect, disconnect_original)) {
        install_failure = "connection cleanup hooks are unavailable";
        return false;
    }
    hook("CL_ModelForIndex", model_for_index, model_for_index_original);
    hook("CL_ParseResourceList", parse_resources, parse_resources_original);
    hook("Mod_NeedCRC", need_crc, need_crc_original);
    hook("Mod_ValidateCRC", validate_crc, validate_crc_original);
    enabled = true;
    connection_owner_thread = GetCurrentThreadId();
    connection_hooks_ready = true;
    resolve_sound_precache_query();
    install_precache_ready_hook();
    install_failure.clear();
    return true;
}

const char* install_error() { return install_failure.c_str(); }

bool install_client() {
    if (client_media_enabled) return true;
    if (!enabled) return false;
    auto* client = api->GetClientBase();
    uint64_t crc = 0;
    if (!client || api->GetModuleCRC64(client, &crc) != MH_GAMESYMBOL_OK || crc != 0x124d6034a6b28b40ULL) {
        install_failure = "unsupported client identity for 32-bit Brass";
        return false;
    }
    try {
        auto symbol = [&](const char* name, mh_gamesymbol_kind_t kind) {
            void* address = nullptr;
            const auto status = api->ResolveGameSymbol(client, name, kind, &address);
            if (status != MH_GAMESYMBOL_OK)
                throw std::runtime_error(std::string(name) + ": " + api->GetGameSymbolStatusString(status));
            return address;
        };
        client_read_short = reinterpret_cast<decltype(client_read_short)>(symbol("GoldCraft_CS_ReadShort", MH_GAMESYMBOL_KIND_FUNCTION));
        client_read_long = reinterpret_cast<decltype(client_read_long)>(symbol("GoldCraft_CS_ReadLong", MH_GAMESYMBOL_KIND_FUNCTION));
        client_bad_read = static_cast<int*>(symbol("GoldCraft_CS_BadRead", MH_GAMESYMBOL_KIND_GLOBAL));
        client_shadow_index = static_cast<int*>(symbol("GoldCraft_CS_ShadowSprite", MH_GAMESYMBOL_KIND_GLOBAL));
        auto* call = static_cast<byte*>(symbol("GoldCraft_CS_BrassModelRead", MH_GAMESYMBOL_KIND_PATCH));
        if (*call != 0xe8 || call + 5 + *reinterpret_cast<int*>(call + 1) != reinterpret_cast<void*>(client_read_short))
            throw std::runtime_error("changed Brass model reader CALL");
        const DWORD relative = DWORD(read_brass_model) - DWORD(call) - 5;
        prepare_patch(call + 1, &relative, sizeof(relative));
        client_media_enabled = true;
        return true;
    } catch (const std::exception& error) {
        install_failure = error.what();
        return false;
    }
}

void register_commands() {
    if (!enabled) return;
    gEngfuncs.pfnRegisterVariable(precache::capability, client_media_enabled ? precache::capability_value : "0", FCVAR_USERINFO);
    // Registration only stores the cvar. A real set populates GoldSrc's
    // connection userinfo, including when the value equals its default.
    gEngfuncs.Cvar_SetValue(precache::capability, client_media_enabled ? float(precache::version) : 0.f);
    gEngfuncs.pfnRegisterVariable(resource_sync::capability, "0", FCVAR_USERINFO);
    sync_registered = true;
    sync_advertised = -1;
    refresh_resource_capability();
    // 1: player models load on first use instead of during admission.
    lazy_players = gEngfuncs.pfnRegisterVariable("gc_precache_lazy_players", "1", FCVAR_ARCHIVE);
    gEngfuncs.pfnAddCommand("gc_precache_stats", stats);
}

void refresh_resource_capability() {
    if (!sync_registered) return;
    const int ready = enabled && client_media_enabled && sync_callbacks.available && sync_callbacks.available();
    if (ready == sync_advertised) return;
    gEngfuncs.Cvar_SetValue(resource_sync::capability, float(ready));
    sync_advertised = ready;
}

void set_resource_sync(ResourceSyncCallbacks callbacks) { sync_callbacks = callbacks; }
void set_native_download_gate(bool (*callback)()) { native_download_gate = callback; }
bool native_download_pending() { return native_download_waiting; }
bool resume_native_download() {
    if (!native_download_waiting || !start_download_original) return false;
    // The original HTTP path may disconnect synchronously. Keep its text alive
    // locally and remove this request before entering native callbacks.
    auto message = std::move(native_download_message);
    const bool has_message = native_download_has_message;
    native_download_waiting = native_download_has_message = false;
    start_download_original(has_message ? message.c_str() : nullptr, 0);
    return true;
}
bool resume_resource_sync() {
    if (!sync_waiting || receiving || !extended || !resource_sync::sync_manifest(manifest_version)) return false;
    sync_waiting = false;
    // The bridge resumes only after every manifest file passed SHA-256.
    sync_verified = true;
    // Only the completed VFS commit can advertise the dictionary. The old
    // engine never receives an unknown command or a persistent userinfo key.
    std::swap(committed_table, incoming_table);
    incoming_table.records.clear();
    incoming_table.generation = 0;
    if (committed_table.generation && gEngfuncs.ServerInfo_ValueForKey && gEngfuncs.pfnServerCmd) {
        const auto* support = gEngfuncs.ServerInfo_ValueForKey(resource_sync::delta_key);
        if (support && !std::strcmp(support, "5")) {
            const auto command = std::string(resource_sync::delta_command) + " " + committed_table.proof() + "\n";
            gEngfuncs.pfnServerCmd(command.c_str());
        }
    }
    model_load_timing = {};
    if (batch_resource_request) native_precache.phase = NativePrecachePhase::arming;
    start_download("Verifying and downloading resources...\n", 0);
    return true;
}

NativePrecacheProgress native_precache_progress() noexcept {
    const auto& progress = native_precache;
    if (progress.phase == NativePrecachePhase::checkingFiles && can_slice_files())
        return {connection_generation_value, progress.fileOrdinal, unsigned(resources.size()), false, true};
    const bool registering = progress.phase == NativePrecachePhase::registering;
    if ((!registering && progress.phase != NativePrecachePhase::loading) || !current_native_precache())
        return {};
    return {connection_generation_value, std::min(progress.completed, progress.total), progress.total, registering};
}

void advance_native_precache() {
    const auto progress = native_precache_progress();
    if (!progress.connection) return;
    if (progress.checkingFiles) {
        run_file_slice(nullptr);
        return;
    }
    if (progress.registering) {
        // Make the original caller's stack-owned registration buffer again.
        // This also handles a native resource appended between two frames.
        native_precache.phase = NativePrecachePhase::arming;
        batch_resource_request();
        return;
    }

    native_precache.phase = NativePrecachePhase::running;
    native_precache.deadline = PrecacheClock::now() + NativeSliceBudget;
    native_precache.started = native_precache.yielded = false;
    ++native_precache.slices;
    slicing_precache = true;
    const int ready = precache_resources_slice();
    slicing_precache = false;
    if (progress.connection != connection_generation() || !current_native_precache()) return;
    if (ready) {
        native_precache.completed = native_precache.total;
        native_precache.phase = NativePrecachePhase::registering;
    } else {
        native_precache.phase = native_precache.yielded ? NativePrecachePhase::loading : NativePrecachePhase::idle;
    }
}

resource_model_cache::Result retire_resource_caches(bool retire_models, bool retire_sounds,
    const resource_model_cache::Engine& engine_cache, const resource_model_cache::Owners& owners) {
    if (!enabled || !original_model_count || !original_sound_count ||
        *original_model_count < 0 || *original_model_count > 1024 || *original_sound_count < 0)
        return {"Native resource cache owners are unavailable"};
    if (retire_models && *original_model_count && (!original_models || !original_crcs))
        return {"Native model cache owners are unavailable"};
    std::vector<resource_model_cache::Model> model_owners;
    std::vector<cache_user_t*> sound_owners;
    try {
        if (retire_models) {
            for (int i = 0, limit = owned_model_limit(); i < limit; ++i) {
                auto* model = model_at(i);
                if (!model || (model->type != mod_studio && model->type != mod_sprite)) continue;
                auto* crc = i < 1024 ? original_crcs + i : &extra_models[i - 1024]->crc;
                std::span<cache_user_t> skins;
                const auto found = skin_caches.find(model);
                if (found != skin_caches.end() && found->second) skins = *found->second;
                model_owners.push_back({model, &crc->checked, &crc->initial, skins});
            }
        }
        if (retire_sounds) {
            if (!original_sounds || (*original_sound_count && !*original_sounds))
                return {"Native sound cache owners are unavailable"};
            for (int i = 0; i < *original_sound_count; ++i) sound_owners.push_back(&(*original_sounds)[i].cache);
            for (const auto& sound : extra_sounds) sound_owners.push_back(&sound->cache);
        }
    } catch (const std::bad_alloc&) { return {"Cannot collect native resource cache owners"}; }
    auto bound_cache = engine_cache;
    bound_cache.load_model = load_model;
    return resource_model_cache::Invalidate(model_owners, sound_owners, bound_cache, owners);
}

void create_entities() {
    if (enabled) for (auto& entity : static_entities) gEngfuncs.CL_CreateVisibleEntity(ET_NORMAL, &entity);
}

void write_status(std::ostream& out) {
    out << "\"modelLoadProfile\":[";
    for (std::size_t i = 0; i < model_load_timing.size(); ++i) {
        if (i) out << ',';
        const auto& t = model_load_timing[i];
        out << "{\"type\":" << i << ",\"calls\":" << t.calls.calls
            << ",\"totalMs\":" << t.calls.totalMs << ",\"maxMs\":" << t.calls.maxMs
            << ",\"slowest\":" << std::quoted(t.slowest.data()) << '}';
    }
    out << "],";
    const auto shadow_index = client_shadow_index ? *client_shadow_index : 0;
    const auto* shadow = enabled && shadow_index >= 0 && shadow_index < model_capacity() ?
        (extended ? models[shadow_index] : legacy_model_precache[shadow_index]) : nullptr;
    out << "\"precache\":{\"version\":" << precache::version << ",\"enabled\":" << enabled
        << ",\"manifestVersion\":" << manifest_version << ",\"manifestGeneration\":" << manifest_generation
        << ",\"manifestReused\":" << reused_records
        << ",\"clientMedia\":" << client_media_enabled << ",\"brassReads\":" << brass_reads
        << ",\"highBrassReads\":" << high_brass_reads << ",\"lastBrassModel\":" << last_brass_model
        << ",\"lastBrassName\":" << std::quoted(last_brass_model < model_slots() && models[last_brass_model] ? models[last_brass_model]->name : "")
        << ",\"error\":" << std::quoted(install_failure) << ",\"extended\":" << extended
        << ",\"storage\":" << std::quoted(extended ? "goldcraft" : "native")
        << ",\"shadowIndex\":" << shadow_index << ",\"shadowName\":" << std::quoted(shadow ? shadow->name : "")
        << ",\"manifestAckAvailable\":" << (manifest_network.transmit != nullptr)
        << ",\"manifestAckSends\":" << manifest_ack_sends
        << ",\"receiving\":" << receiving << ",\"resources\":" << (extended ? resources.size() : manifest_total)
        << ",\"nativeFileCheckCalls\":" << native_precache.fileChecks.calls
        << ",\"nativeFileCheckMs\":" << native_precache.fileChecks.totalMs
        << ",\"nativeFileCheckMaxMs\":" << native_precache.fileChecks.maxMs
        << ",\"nativeFileSlices\":" << native_precache.fileSlices
        << ",\"nativePrecacheSlices\":" << native_precache.slices
        << ",\"nativePrecacheCompleted\":" << native_precache.completed << ",\"nativePrecacheTotal\":" << native_precache.total
        << ",\"total\":" << manifest_total << ",\"models\":" << model_capacity() << ",\"sounds\":" << (extended ? sounds.size() : 512)
        << ",\"cachedModels\":" << (enabled ? model_count() : 0)
        << ",\"cachedSounds\":" << (enabled ? *original_sound_count + (extended ? extra_sounds.size() : 0) : 0)
        << ",\"checks\":" << (enabled ? *consistency_count : 0) << ",\"manifests\":" << manifests << ",\"resets\":" << resets
        << ",\"lazyPlayers\":" << (lazy_players ? lazy_players->value : 0.f) << ",\"deferredModels\":" << deferred_models
        << ",\"modelScanDeferred\":" << model_scan_deferred << ",\"modelScanBrushes\":" << model_scan_brushes
        << ",\"modelScanNative\":" << model_scan_native
        << ",\"highModelReads\":" << high_model_reads << ",\"highSoundReads\":" << high_sound_reads
        << ",\"highModelLookups\":" << high_model_lookups << ",\"lastModelRead\":" << last_model_read
        << ",\"lastSoundRead\":" << last_sound_read << ",\"lastModelLookup\":" << last_model_lookup
        << ",\"staticEntities\":" << static_entities.size() << ",\"soundObservations\":[";
    unsigned count = 0;
    for (const auto& sound : sound_observations) {
        if (count++) out << ',';
        out << "{\"index\":" << sound.index << ",\"ambient\":" << sound.ambient
            << ",\"name\":" << std::quoted(sound.name) << '}';
    }
    const auto* view = gEngfuncs.GetViewModel ? gEngfuncs.GetViewModel() : nullptr;
    out << "],\"brassObservations\":[";
    count = 0;
    for (const auto& brass : brass_observations) {
        if (count++) out << ',';
        out << "{\"index\":" << brass.index << ",\"name\":" << std::quoted(brass.name) << '}';
    }
    out << "],\"viewModelIndex\":" << (view ? view->curstate.modelindex : 0)
        << ",\"viewModelName\":" << std::quoted(view && view->model ? view->model->name : "")
        << ",\"highEntities\":[";
    count = 0;
    if (enabled && gEngfuncs.GetEntityByIndex) for (int i = 1; i < 2048; ++i) {
        const auto* entity = gEngfuncs.GetEntityByIndex(i);
        if (!entity || unsigned(entity->curstate.modelindex) < precache::media_escape ||
            entity->curstate.modelindex < 0 || !entity->model) continue;
        if (count++) out << ',';
        out << "{\"entity\":" << i << ",\"index\":" << entity->curstate.modelindex
            << ",\"name\":" << std::quoted(entity->model->name) << '}';
    }
    out << "]}";
}
}

extern "C" const GoldCraftPrecacheAPI* GoldCraft_GetPrecacheAPI() {
    using namespace goldcraft::client_precache;
    static const GoldCraftPrecacheAPI result{sizeof(GoldCraftPrecacheAPI), 1,
        model_count, model_index, model_at, model_capacity};
    return enabled ? &result : nullptr;
}

extern "C" const GoldCraftModelScanAPI* GoldCraft_GetModelScanAPI() {
    using namespace goldcraft::client_precache;
    static const GoldCraftModelScanAPI result{sizeof(GoldCraftModelScanAPI), 1,
        connection_generation, inspect_model_scan};
    return enabled && connection_hooks_ready ? &result : nullptr;
}


extern "C" const GoldCraftSoundPrecacheAPI* GoldCraft_GetSoundPrecacheAPI() {
    using namespace goldcraft::client_precache;
    static const GoldCraftSoundPrecacheAPI result{sizeof(GoldCraftSoundPrecacheAPI), 1, inspect_sound_precache};
    return enabled && connection_hooks_ready && sound_connection_state && sound_signon ? &result : nullptr;
}

extern "C" const GoldCraftConnectionAPI* GoldCraft_GetConnectionAPI() {
    using namespace goldcraft::client_precache;
    static const GoldCraftConnectionAPI result{sizeof(GoldCraftConnectionAPI), 1, connection_generation};
    // The token is observable only after the existing identity-gated cleanup
    // hooks are installed. It does not depend on the resource refresh feature.
    return connection_hooks_ready ? &result : nullptr;
}

extern "C" const GoldCraftModelOwnersAPI* GoldCraft_GetModelOwnersAPI() {
    using namespace goldcraft::client_precache;
    static const GoldCraftModelOwnersAPI result{sizeof(GoldCraftModelOwnersAPI), 1,
        owned_model_limit, model_index, model_at};
    return enabled ? &result : nullptr;
}

extern "C" const GoldCraftPrecacheReadyAPI* GoldCraft_GetPrecacheReadyAPI() {
    using namespace goldcraft::client_precache;
    static const GoldCraftPrecacheReadyAPI result{sizeof(GoldCraftPrecacheReadyAPI), 1,
        subscribe_precache_ready, unsubscribe_precache_ready};
    return precache_ready_available() ? &result : nullptr;
}
