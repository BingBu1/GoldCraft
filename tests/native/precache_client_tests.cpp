// Exercise production routing and reversible patches, not a second parser.
#include "../../native/client/precache_client.cpp"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <iostream>

cl_enginefunc_t gEngfuncs{};
using namespace goldcraft::client_precache;
namespace resource_model_cache = goldcraft::resource_model_cache;

namespace {
std::vector<byte> packet;
size_t bit_cursor;
int native_parses, downloads, native_count;
int cursor, truncated, consistency, force;
unsigned sentinel_checks = 0, sentinel_failures = 0;
unsigned sync_checks{}, sync_begins{}, sync_cancels{};
bool sync_available = true;
std::vector<goldcraft::resource_update::Resource> captured;
std::uint64_t captured_generation{};
std::vector<std::unique_ptr<resource_t>> allocated_resources;
void __cdecl parse_error(const char*, ...) { throw std::runtime_error("malformed packet"); }
void __cdecl diagnostic(const char*, ...) {}

void __cdecl begin_bits(void*) { bit_cursor = size_t(cursor) * 8; }
void __cdecl finish_bits(void*) { cursor = int((bit_cursor + 7) / 8); }
unsigned __cdecl bits(int count) {
    unsigned result = 0;
    for (int i = 0; i < count; ++i, ++bit_cursor) {
        if (bit_cursor / 8 >= packet.size()) { truncated = 1; return result; }
        result |= unsigned((packet[bit_cursor / 8] >> (bit_cursor % 8)) & 1) << i;
    }
    return result;
}
void load_packet(std::initializer_list<std::pair<unsigned, int>> fields) {
    packet.assign(1, 0xCC); // Verify lookahead restores a nonzero read position.
    size_t position = 8;
    for (const auto& [value, width] : fields) {
        for (int i = 0; i < width; ++i, ++position) {
            if (position / 8 >= packet.size()) packet.push_back(0);
            packet[position / 8] |= byte(((value >> i) & 1) << (position % 8));
        }
    }
    cursor = 1; truncated = 0;
}
void legacy_resources() {
    assert(!extended && cursor == 1 && !truncated);
    begin_bits(nullptr); native_count = int(bits(12)); finish_bits(nullptr);
    ++native_parses;
}
void valid_manifest() {
    load_packet({{goldcraft::precache::marker, 12}, {goldcraft::precache::magic, 32},
        {goldcraft::precache::version, 8}, {0, 32}, {0, 32}, {0, 16}, {0, 1}});
    parse_resources();
}

void check_sentinel(bool condition, const char* label) {
    ++sentinel_checks;
    if (!condition) {
        ++sentinel_failures;
        std::cerr << "model terminator: " << label << '\n';
    }
}

void resource_chunk(unsigned total, unsigned first, const std::vector<unsigned>& indices) {
    packet.assign(1, 0xCC);
    size_t position = 8;
    const auto put = [&](unsigned value, unsigned width) {
        for (unsigned i = 0; i < width; ++i, ++position) {
            if (position / 8 >= packet.size()) packet.push_back(0);
            packet[position / 8] |= byte(((value >> i) & 1) << (position % 8));
        }
    };
    put(goldcraft::precache::marker, 12); put(goldcraft::precache::magic, 32);
    put(goldcraft::precache::version, 8); put(total, 32); put(first, 32);
    put(unsigned(indices.size()), 16);
    for (const auto index : indices) {
        put(t_model, 4);
        const auto name = "models/terminator_" + std::to_string(index) + ".mdl";
        for (const auto character : name) put(byte(character), 8);
        put(0, 8); put(index, 32); put(32, 24); put(0, 3); put(0, 1);
    }
    if (first + indices.size() == total) put(0, 1); // No consistency list.
    cursor = 1; truncated = 0;
    parse_resources();
}

// Match the documented native name scan in C++, with an instrumented storage
// boundary. An old table fails safely instead of dereferencing unowned memory.
int native_name_lookup(model_t* const* slot_one, const char* name, unsigned& compared) {
    compared = 0;
    for (unsigned index = 1; index < models.size(); ++index) {
        const auto* model = slot_one[index - 1];
        if (!model) {
            check_sentinel(true, "native missing-name search reached NULL within physical storage");
            return -1;
        }
        ++compared;
        if (!_stricmp(model->name, name)) return int(index);
    }
    check_sentinel(false, "native missing-name search exhausted physical storage without NULL");
    return -2;
}

void model_terminator_tests(DWORD& model_operand, const std::array<DWORD, 5>& limits) {
    resource_t list{};
    needed = &list;
    read_string = []() -> const char* {
        static std::string value;
        value.clear();
        for (unsigned count = 0; count < 64; ++count) {
            const auto character = bits(8);
            if (truncated || !character) return value.c_str();
            value.push_back(char(character));
        }
        throw std::runtime_error("fixture resource name overflow");
    };
    zero_alloc = [](unsigned size) -> void* {
        assert(size == sizeof(resource_t));
        allocated_resources.push_back(std::make_unique<resource_t>());
        return allocated_resources.back().get();
    };
    model_for_index_original = [](int index) -> model_t* { return models.at(index); };
    int client_bad = 0;
    client_bad_read = &client_bad;
    client_read_short = []() { return int(bits(16)); };
    client_read_long = []() { return int(bits(32)); };
    read_short = client_read_short;
    read_long = client_read_long;

    model_t ordinary{}, final{};
    std::strcpy(ordinary.name, "models/ordinary.mdl");
    std::strcpy(final.name, "models/final.mdl");
    for (const unsigned slots : {512u, 513u, 879u, 4096u, 65535u, 65536u, 70001u}) {
        reset_client();
        list.pNext = list.pPrev = &list;
        allocated_resources.clear();
        check_sentinel(model_capacity() == 512, "reset preserves the stock API capacity");
        // Actual resource parser grows the production vector; no second parser
        // or manually resized replacement table participates in these cases.
        resource_chunk(2, 0, {1});
        check_sentinel(receiving && manifest_next == 1 && resources.size() == 1,
            "first chunk keeps the download pending");
        resource_chunk(2, 1, {slots - 1});
        check_sentinel(!receiving && resources.size() == 2 && model_capacity() == int(slots),
            "final chunk exposes only the advertised model slots");
        check_sentinel(models.size() == size_t(slots) + 1,
            "one extra physical slot exists outside the public index range");
        check_sentinel(std::all_of(limits.begin(), limits.end(), [slots](DWORD value) { return value == slots; }),
            "every engine index limit excludes the terminator");
        check_sentinel(model_operand == DWORD(models.data()), "growth refreshes the engine table operand");
        // The native loader populates model handles through that operand.
        auto* const storage = reinterpret_cast<model_t**>(model_operand);
        for (unsigned index = 1; index < slots; ++index) storage[index] = &ordinary;
        storage[slots - 1] = &final;
        unsigned compared = 0;
        check_sentinel(native_name_lookup(storage + 1, "sprites/not_precached.spr", compared) == -1 && compared == slots - 1,
            "a missing name stops after all loaded entries");
        check_sentinel(native_name_lookup(storage + 1, "MODELS/FINAL.MDL", compared) == int(slots - 1),
            "the last legal model remains case-insensitively findable");
        check_sentinel(model_for_index(int(slots - 1)) == &final && model_for_index(int(slots)) == nullptr,
            "native index lookup rejects the terminator");
        for (const auto index : {slots - 1, slots}) {
            const auto load_index = [&] {
                if (index < goldcraft::precache::media_escape) load_packet({{index, 16}});
                else load_packet({{goldcraft::precache::media_escape, 16}, {index, 32}});
                begin_bits(nullptr);
            };
            bool rejected = false;
            load_index();
            try { check_sentinel(read_model_index() == index, "wire reader preserves the last valid index"); }
            catch (const std::runtime_error&) { rejected = true; }
            check_sentinel(rejected == (index == slots), "wire reader rejects exactly the public upper bound");
            rejected = false;
            load_index();
            try { check_sentinel(read_brass_model() == int(index), "Brass reader preserves the last valid index"); }
            catch (const std::runtime_error&) { rejected = true; }
            check_sentinel(rejected == (index == slots), "Brass reader rejects exactly the public upper bound");
        }
        // Append a further chunk in a fresh connection after populating the
        // first table, so its old terminator becomes a legal model slot.
        reset_client();
        list.pNext = list.pPrev = &list;
        allocated_resources.clear();
        resource_chunk(2, 0, {slots - 1});
        auto* const before_growth = reinterpret_cast<model_t**>(model_operand);
        for (unsigned index = 1; index < slots; ++index) before_growth[index] = &ordinary;
        resource_chunk(2, 1, {slots + 7});
        auto* const grown = reinterpret_cast<model_t**>(model_operand);
        check_sentinel(model_capacity() == int(slots + 8) && grown[slots - 1] == &ordinary,
            "later chunk preserves old loaded handles");
        for (unsigned index = slots; index < slots + 8; ++index) grown[index] = &ordinary;
        check_sentinel(native_name_lookup(grown + 1, "sprites/not_precached.spr", compared) == -1 && compared == slots + 7,
            "growing a populated table moves the NULL terminator");
    }
    reset_client();
    allocated_resources.clear();
    check_sentinel(model_capacity() == 512 && models.size() == 513 && models.back() == nullptr,
        "teardown shrinks logical storage and clears the terminator");
    reset_client();
    check_sentinel(models.size() == 513 && models.back() == nullptr, "repeated teardown preserves the terminator");
}

void capability_readiness_tests() {
    std::vector<float> advertised;
    static std::vector<float>* writes;
    writes = &advertised;
    gEngfuncs.Cvar_SetValue = [](const char* name, float value) {
        assert(std::string(name) == goldcraft::resource_sync::capability);
        writes->push_back(value);
    };
    sync_registered = false;
    sync_advertised = -1;
    enabled = client_media_enabled = true;
    sync_available = false;
    set_resource_sync({[]() { return sync_available; }, nullptr, nullptr});
    refresh_resource_capability();
    assert(advertised.empty());
    sync_registered = true;
    refresh_resource_capability();
    assert(advertised == std::vector<float>{0});
    sync_available = true; // Renderer finishes only after downstream HUD_Init.
    refresh_resource_capability();
    refresh_resource_capability();
    assert((advertised == std::vector<float>{0, 1}));
    sync_available = false;
    refresh_resource_capability();
    assert((advertised == std::vector<float>{0, 1, 0}));
    set_resource_sync({});
    sync_registered = false;
    sync_available = true;
    std::cout << "Resource capability delayed readiness and revocation passed\n";
}

void resource_sync_tests() {
    using goldcraft::resource_sync::manifest_version;
    resource_t list{};
    needed = &list;
    const auto clean = [&] {
        reset_client(); list.pPrev = list.pNext = &list; allocated_resources.clear(); captured.clear();
    };
    set_resource_sync({[] { return sync_available; },
        [](std::uint64_t generation, const std::vector<goldcraft::resource_update::Resource>& items) -> const char* {
            // Parsing must finish before the asynchronous receiver can inspect
            // the manifest, and it must not have started native downloading.
            assert(!receiving && sync_waiting && bit_cursor <= std::size_t(cursor) * 8);
            captured = items; captured_generation = generation; ++sync_begins; return nullptr;
        }, [] { ++sync_cancels; }});
    read_data = [](void* output, int count) { for (int i=0;i<count;++i) static_cast<byte*>(output)[i]=byte(bits(8)); return count; };
    const auto make = [&](unsigned total, unsigned first, unsigned count, std::uint64_t generation,
                          unsigned version=manifest_version, bool required=true, unsigned size=22000000,
                          unsigned type=t_generic, unsigned flags=0, int ref=-1,
                          const goldcraft::resource_sync::ManifestTable* target=nullptr) {
        packet.assign(1, 0xcc); std::size_t position=8;
        const auto put = [&](unsigned value, unsigned width) {
            // ReHLDS MSG_WriteBits saturates narrow fields; it does not truncate.
            if (width < 32) value = (std::min)(value, (1u << width) - 1);
            for(unsigned i=0;i<width;++i,++position) {
                if(position/8>=packet.size())packet.push_back(0);
                packet[position/8]|=byte(((value>>i)&1)<<(position%8));
            }
        };
        put(goldcraft::precache::marker,12);put(goldcraft::precache::magic,32);put(version,8);
        put(total,32);put(first,32);put(count,16);
        if(goldcraft::resource_sync::sync_manifest(version)){put(unsigned(generation),32);put(unsigned(generation>>32),32);}
        if (target && !first) {
            for(auto b:committed_table.digest)put(b,8);
            for(auto b:target->digest)put(b,8);
        }
        for(unsigned i=0;i<count;++i) {
            if(target) {
                put(ref>=0,1);
                if(ref>=0){put(unsigned(ref),16);put(first+i+1,32);continue;}
            }
            put(type,4);const std::string name=type==t_sound?"effect.wav":"models/update.mdl";
            for(unsigned char c:name)put(c,8);put(0,8);put(first+i+1,32);put(size,24);put(flags,3);
            if(flags&RES_CUSTOM)for(int j=0;j<16;++j)put(0,8);
            put(0,1);
            if(goldcraft::resource_sync::sync_manifest(version)) {
                put(required,1);if(required){put(size,32);for(unsigned j=0;j<32;++j)put(j+first+i,8);}
            }
        }
        if(first+count==total)put(0,1);
        cursor=1;truncated=0;
    };
    const auto check=[&](bool value){++sync_checks;assert(value);};
    clean();const int before=downloads;
    make(2,0,1,0x1234567800000001ULL);parse_resources();
    check(receiving && !sync_waiting && downloads==before && sync_begins==0);
    make(2,1,1,0x1234567800000001ULL);parse_resources();
    check(!receiving && sync_waiting && downloads==before && sync_begins==1);
    check(captured.size()==2 && captured_generation==0x1234567800000001ULL);
    check(captured[0].expected.size==22000000 && resources[0]->nDownloadSize==22000000);
    check(captured[1].expected.sha256[31]==32 && captured[0].name=="models/update.mdl");
    check(!sync_verified);
    check(resume_resource_sync() && downloads==before+1 && sync_verified);
    check(!resume_resource_sync() && downloads==before+1);
    clean();check(!sync_waiting && sync_resources.empty() && !resume_resource_sync() && !sync_verified);
    using goldcraft::resource_sync::delta_version;
    const auto base = committed_table;
    auto target = base;
    check(target.seal(base.generation+1));
    const auto delta = [&](int ref, unsigned first=0) {
        make(2,first,1,target.generation,delta_version,true,22000000,t_generic,0,ref,&target);
    };
    const auto reject = [&] {
        bool rejected = false;
        try { parse_resources(); } catch(const std::runtime_error&) { rejected=true; }
        check(rejected && captured.empty() && !sync_waiting);
        clean();
    };
    delta(0); parse_resources(); check(receiving && captured.empty());
    clean(); check(committed_table.generation==base.generation);
    delta(2); reject(); // out of bounds
    delta(0); packet.resize(packet.size()-3); reject();
    delta(0); committed_table.digest[0]^=1; reject(); committed_table=base;
    delta(0); committed_table={}; reject(); committed_table=base;
    delta(1); parse_resources(); delta(-1,1); reject(); // wrong in-range record
    target.digest[0]^=1;
    delta(0); parse_resources(); delta(-1,1); reject();
    target.digest[0]^=1;
    delta(0); parse_resources(); make(2,1,1,target.generation); reject();
    delta(0); parse_resources(); delta(-1,1); parse_resources();
    check(captured.size()==2 && reused_records==1 && sync_waiting);
    check(captured[0].expected.sha256[31]==31 && captured[1].expected.sha256[31]==32);
    check(committed_table.generation==base.generation && incoming_table.digest==target.digest);
    clean();
    committed_table={};
    for (unsigned size : {1u, 0xfffffeu, 0xffffffu, 0x1000000u,
                          goldcraft::resource_sync::max_file_size}) {
        make(1,0,1,1,manifest_version,true,size);parse_resources();
        check(captured.size()==1 && captured[0].expected.size==size);
        check(resources[0]->nDownloadSize==int(size));
        clean();
    }
    make(1,0,1,1,manifest_version,true,32,t_sound);parse_resources();
    check(captured.size()==1 && captured[0].name=="sound/effect.wav");
    clean();make(1,0,1,1,manifest_version,false,32,t_decal);parse_resources();
    check(captured.empty() && sync_waiting);
    for(unsigned scenario=0;scenario<9;++scenario) {
        clean();bool rejected=false;
        if(scenario==0)sync_available=false;
        if(scenario==1 || scenario==2) {make(2,0,1,1);parse_resources();}
        make(scenario==1||scenario==2?2:1,scenario==1||scenario==2?1:0,1,
             scenario==3?0:scenario==1?2:1,scenario==2?goldcraft::precache::version:manifest_version,
             true,scenario==4?0:scenario==5?goldcraft::resource_sync::max_file_size+1:32,
             scenario==6?t_decal:t_generic,scenario==7?RES_CUSTOM:0);
        if(scenario==8)packet.resize(packet.size()-8);
        try {parse_resources();}catch(const std::runtime_error&){rejected=true;}
        check(rejected);sync_available=true;
    }
    clean();set_resource_sync({});
    check(sync_cancels>0);
    valid_manifest();check(!sync_waiting && downloads==before+2); // v3 still native.
    clean();needed=nullptr;
    std::cout << "resource sync parser: " << sync_checks << " checks, 0 failures\n";
}

void resource_transport_tests(const std::filesystem::path& directory) {
    unsigned assertions{};
    const auto check = [&](bool value) { ++assertions; if (!value) throw std::runtime_error("transport consumer assertion"); };
    resource_t list{}; needed = &list;
    read_string = []() -> const char* {
        static std::string text; text.clear();
        for (unsigned i = 0; i != 64; ++i) {
            const auto c = bits(8); if (truncated || !c) return text.c_str();
            text.push_back(char(c));
        }
        throw std::runtime_error("transport string overflow");
    };
    read_data = [](void* output, int size) { for (int i = 0; i < size; ++i) static_cast<byte*>(output)[i] = byte(bits(8)); return size; };
    zero_alloc = [](unsigned size) -> void* {
        if (size != sizeof(resource_t)) throw std::runtime_error("unexpected resource allocation size");
        allocated_resources.push_back(std::make_unique<resource_t>()); return allocated_resources.back().get();
    };
    for (bool v4 : {false, true}) {
        reset_client(); list.pPrev = list.pNext = &list; allocated_resources.clear(); captured.clear();
        sync_begins = 0; const auto before = downloads;
        set_resource_sync({[] { return true; },
            [](std::uint64_t generation, const std::vector<goldcraft::resource_update::Resource>& values) -> const char* {
                if (receiving || !sync_waiting) throw std::runtime_error("update began before final chunk");
                captured = values; captured_generation = generation; ++sync_begins; return nullptr;
            }, [] { ++sync_cancels; }});
        const std::string stem = v4 ? "v4" : "v3";
        std::ifstream stream(directory / (stem + ".packets"), std::ios::binary); check(bool(stream));
        unsigned groups{}, chunks{}, largestChunkGroup{};
        for (std::uint32_t length; stream.read(reinterpret_cast<char*>(&length), 4);) {
            check(length && length <= 65536); packet.resize(length);
            check(bool(stream.read(reinterpret_cast<char*>(packet.data()), length)));
            cursor = truncated = 0; unsigned chunkGroup{};
            while (std::size_t(cursor) < packet.size()) {
                const auto service = packet[cursor++];
                if (service == 1) continue; // Native reliable svc_nop preceding the manifest.
                if (service == 45) { check(packet.size() - cursor >= 8); cursor += 8; }
                else if (service == 56) {
                    do { check(std::size_t(cursor) < packet.size()); } while (packet[cursor++]);
                } else if (service == 43) {
                    check(downloads == before && sync_begins == 0);
                    parse_resources(); ++chunks; ++chunkGroup;
                    check(!truncated && std::size_t(cursor) <= packet.size());
                    if (receiving) check(downloads == before && sync_begins == 0);
                } else throw std::runtime_error("unexpected manifest service");
            }
            largestChunkGroup = (std::max)(largestChunkGroup, chunkGroup); ++groups;
        }
        check(stream.eof() && groups > 1 && chunks == 32 && largestChunkGroup > 1);
        check(!receiving && manifest_next == 4057 && resources.size() == 4057);
        check(v4 ? sync_begins == 1 && downloads == before && sync_waiting : sync_begins == 0 && downloads == before + 1);
        check(checks.size() == (4056 / 97 + 1));
        std::ifstream expected(directory / (stem + ".expected"), std::ios::binary); check(bool(expected));
        const auto number = [&] { std::uint32_t value{}; check(bool(expected.read(reinterpret_cast<char*>(&value), 4))); return value; };
        check(number() == resources.size());
        std::size_t required{};
        for (const auto* resource : resources) {
            check(number() == unsigned(resource->type)); check(number() == unsigned(resource->nIndex));
            check(number() == unsigned(resource->nDownloadSize)); check(number() == resource->ucFlags);
            std::array<char, 64> name{}; std::array<byte, 16> md5{}; std::array<byte, 32> reserved{}, sha{};
            check(bool(expected.read(name.data(), name.size())));
            check(bool(expected.read(reinterpret_cast<char*>(md5.data()), md5.size())));
            check(bool(expected.read(reinterpret_cast<char*>(reserved.data()), reserved.size())));
            check(std::strcmp(name.data(), resource->szFileName) == 0);
            if (resource->ucFlags & RES_CUSTOM) check(std::memcmp(md5.data(), resource->rgucMD5_hash, md5.size()) == 0);
            check(std::memcmp(reserved.data(), resource->rguc_reserved, reserved.size()) == 0);
            const bool hasIdentity = number() != 0; const auto fullSize = number();
            check(bool(expected.read(reinterpret_cast<char*>(sha.data()), sha.size())));
            if (hasIdentity) {
                check(required < captured.size()); const auto& identity = captured[required++];
                check(identity.name == name.data() && identity.expected.size == fullSize && identity.expected.sha256 == sha);
            }
        }
        check(expected.peek() == EOF && required == captured.size());
        if (v4) {
            check(captured_generation == 0x1122334455667788ull && resume_resource_sync());
            check(downloads == before + 1 && !resume_resource_sync());
        }
    }
    reset_client(); allocated_resources.clear(); set_resource_sync({}); needed = nullptr;
    std::cout << "production batched manifest consumer: " << assertions << " checks, 0 failures\n";
}
}

void model_owner_tests() {
    std::array<model_t, 2> originals{};
    int count = int(originals.size());
    original_models = originals.data(); original_model_count = &count;
    extra_models.clear(); extra_model_indices.clear();
    enabled = false;
    check_sentinel(!GoldCraft_GetModelOwnersAPI(), "uninstalled owner API unavailable");
    enabled = true;
    const auto* api = GoldCraft_GetModelOwnersAPI();
    check_sentinel(api && api->version == 1 && api->size == sizeof(*api), "owner ABI identity");
    check_sentinel(api->index_limit() == count, "original-only owner range");
    for (int i = 0; i < 2; ++i) {
        auto value = std::make_unique<Model>();
        value->model.type = i == 0 ? mod_studio : mod_sprite;
        extra_model_indices.emplace(&value->model, unsigned(extra_models.size()));
        extra_models.push_back(std::move(value));
    }
    for (bool connected : {true, false}) {
        extended = connected;
        check_sentinel(model_count() == count + (connected ? 2 : 0), "connection API retains old range");
        check_sentinel(api->index_limit() == 1026, "owner range survives disconnect");
        check_sentinel(api->model_at(2) == nullptr && api->model_at(1023) == nullptr,
                       "sparse unused original slots are not synthetic owners");
        for (int i = 0; i < 2; ++i) {
            check_sentinel(api->model_at(i) == &originals[i], "original owner retained");
            auto* model = &extra_models[i]->model;
            check_sentinel(api->model_at(1024 + i) == model && api->model_index(model) == 1024 + i,
                           "extra owner round trip after disconnect");
        }
        check_sentinel(!api->model_at(-1) && !api->model_at(1026), "owner bounds rejected");
    }
    model_t foreign{};
    check_sentinel(api->model_index(&foreign) == -1, "foreign owner rejected");
    std::array<CRC, 2> crcs{};
    original_crcs = crcs.data();
    originals[0].type = mod_studio; originals[1].type = mod_sprite;
    skin_caches[&extra_models[0]->model] = std::make_unique<std::array<cache_user_t, 32>>();
    std::array<Sound, 2> native_sounds{};
    Sound* native_sound_data = native_sounds.data();
    int sound_count = int(native_sounds.size());
    original_sounds = &native_sound_data; original_sound_count = &sound_count;
    extra_sounds.push_back(std::make_unique<Sound>());
    struct Observation { int validation{}, release{}; model_t* skinned{}; } observation{0, 0, &extra_models[0]->model};
    resource_model_cache::Owners owners{&observation,
        [](void* context, std::span<const resource_model_cache::Model> values) -> const char* {
            auto& state = *static_cast<Observation*>(context); ++state.validation;
            check_sentinel(values.size() == 4, "real owner collector includes original and disconnected extra models");
            int skins{};
            for (const auto& value : values) {
                check_sentinel(value.crc_checked && value.crc_initial, "real owner collector includes version CRC slots");
                if (value.value == state.skinned) {
                    check_sentinel(value.skins.size() == 32, "real allocated skin slots forwarded"); ++skins;
                } else check_sentinel(value.skins.empty(), "collector does not allocate missing skins");
            }
            check_sentinel(skins == 1, "one actual skin owner");
            return nullptr;
        }, [](void* context, std::span<const resource_model_cache::Model>) {
            ++static_cast<Observation*>(context)->release; return true;
        }};
    const resource_model_cache::Engine cache_engine{
        [](int clear) { check_sentinel(clear == 1, "collector retains original sound stop argument"); },
        [](cache_user_t*) { check_sentinel(false, "empty caches are not freed"); },
        [](model_t*) { check_sentinel(false, "disconnected sprite has no header to unload"); }};
    check_sentinel(bool(retire_resource_caches(true, true, cache_engine, owners)), "real complete owner collection retired");
    check_sentinel(observation.validation == 1 && observation.release == 1, "real owners retire once");
    check_sentinel(originals[0].needload == 1 && extra_models[1]->model.needload == 1,
                   "all retained native and extra models reload normally");
    skin_caches.clear(); extra_sounds.clear();
    original_crcs = nullptr; original_sounds = nullptr; original_sound_count = nullptr;
    extra_models.clear(); extra_model_indices.clear();
    original_models = nullptr; original_model_count = nullptr; enabled = false;
}

void model_slot_identity_tests() {
    static std::array<model_t, 1024> originals;
    static std::array<CRC, 1024> crcs;
    static int count;
    static unsigned native_calls;
    reset_client();
    valid_manifest();
    original_models = originals.data();
    original_crcs = crcs.data();
    original_model_count = &count;
    count = int(originals.size());
    native_calls = 0;

    // hw 10210 Mod_FindName (23E64E..23E709): the first unused slot
    // is a fallback, and a non-Studio/alias candidate overrides it.
    // Renaming resets CRC but does not release old Studio cache data.
    find_model_original = [](int crc, const char* name) -> model_t* {
        ++native_calls;
        model_t* reuse = nullptr;
        for (int i = 0; i < count; ++i) {
            auto* model = &originals[i];
            if (!_stricmp(model->name, name)) return model;
            if (model->needload == 2 &&
                (!reuse || (model->type != mod_studio && model->type != mod_alias)))
                reuse = model;
        }
        auto* slot = count < int(originals.size()) ? &originals[count++] : reuse;
        if (!slot) throw std::runtime_error("native model table full");
        crcs[slot - originals.data()] = {crc, 0, 0};
        std::strcpy(slot->name, name);
        slot->needload = 1;
        return slot;
    };
    auto& studio = originals[0];
    studio.type = mod_studio;
    std::strcpy(studio.name, "models/old.mdl");
    studio.needload = 2;
    studio.cache.data = &studio;
    crcs[0] = {1, 1, 123};
    check_sentinel(find_model(1, studio.name) == &studio, "known name retains its original owner");
    auto* fresh = find_model(1, "models/new.mdl");
    check_sentinel(fresh != &studio && !fresh->cache.data && native_calls == 0,
                   "full table cannot give new name an old Studio header");
    check_sentinel(!std::strcmp(studio.name, "models/old.mdl") && studio.cache.data == &studio &&
                   crcs[0].initial == 123, "old Studio identity and CRC survive");
    check_sentinel(find_model(1, "MODELS/NEW.MDL") == fresh, "new owner stays stable");

    auto& sprite = originals[1];
    sprite.type = mod_sprite;
    sprite.needload = 2;
    msurface_t prior_surface{};
    sprite.numsurfaces = 1;
    sprite.surfaces = &prior_surface;
    std::strcpy(sprite.name, "sprites/old.spr");
    check_sentinel(find_model(0, sprite.name) == &sprite, "original sprite name is indexed");
    check_sentinel(find_model(1, "sprites/new.spr") == &sprite &&
                   native_calls == (fresh == &studio ? 2u : 1u), "safe native recycling remains available");
    check_sentinel(sprite.numsurfaces == 0 && !sprite.surfaces,
                   "native recycling discards the former BSP surface reference");
    check_sentinel(find_model(1, "sprites/old.spr") != &sprite ||
                   !std::strcmp(sprite.name, "sprites/old.spr"), "recycled name mapping is erased");

    // A never-loaded deferred player has the initial brush type. When the
    // next map binds it again, a subsequent name must not steal this slot.
    auto& deferred = originals[2];
    std::strcpy(deferred.name, "models/player/test/test.mdl");
    deferred.needload = 2;
    cvar_t toggle{};
    toggle.value = 1;
    lazy_players = &toggle;
    sync_verified = true;
    check_sentinel(precache_model(deferred.name, 0, 1) == &deferred && deferred.needload == 1,
                   "binding the deferred player reserves its native slot");
    check_sentinel(find_model(1, "models/next.mdl") != &deferred &&
                   !std::strcmp(deferred.name, "models/player/test/test.mdl"),
                   "later registration keeps the deferred player's network slot");

    auto* extra = find_model(1, "models/network-lazy.mdl");
    check_sentinel(model_index(extra) >= 1024, "extended slot was allocated");
    auto& brush = originals[3];
    std::strcpy(brush.name, "*301");
    dmodel_t submodel{};
    mtexinfo_t texinfo{};
    brush.numsubmodels = brush.numtexinfo = 1;
    brush.submodels = &submodel;
    brush.texinfo = &texinfo;
    brush.numsurfaces = 1;
    brush.surfaces = &prior_surface;
    studio.submodels = &submodel;
    studio.texinfo = &texinfo;
    auto& permanent = originals[4];
    permanent = brush;
    permanent.needload = 3;
    sprite.needload = 0;
    sprite.numsurfaces = studio.numsurfaces = 1;
    sprite.surfaces = studio.surfaces = &prior_surface;
    sprite.cache.data = &sprite;
    studio.needload = 0;
    auto* extra_sprite = find_model(1, "sprites/extended.spr");
    extra_sprite->needload = 0;
    extra_sprite->type = mod_sprite;
    extra_sprite->numsurfaces = 1;
    std::array<GLuint, 27> retired_surface{};
    retired_surface[23] = 123;
    extra_sprite->surfaces = reinterpret_cast<msurface_t*>(retired_surface.data());
    extra_sprite->cache.data = &retired_surface;
    auto* extra_brush = find_model(1, "*extended");
    *extra_brush = brush;
    std::strcpy(extra_brush->name, "*extended");
    std::array<GLuint, 27> brush_surface{};
    extra_brush->surfaces = reinterpret_cast<msurface_t*>(brush_surface.data());

    const auto original_clear = clear_models_original;
    clear_models_original = [] {
        check_sentinel(originals[1].numsurfaces == 0 && !originals[1].surfaces &&
                       originals[1].cache.data == &originals[1] && originals[1].needload == 0,
                       "native clear receives the live sprite without its old BSP fields");
        check_sentinel(originals[0].numsurfaces == 0 && !originals[0].surfaces &&
                       originals[0].cache.data == &originals[0] && originals[0].needload == 0,
                       "native clear retains the Studio cache and load state");
        check_sentinel(originals[3].numsurfaces == 1 && originals[3].surfaces &&
                       originals[3].submodels && originals[3].texinfo,
                       "native clear receives the live BSP bindings");
        // Native Mod_ClearAll marks a loaded non-permanent brush unreferenced.
        originals[3].needload = 2;
    };
    clear_models();
    clear_models_original = original_clear;
    check_sentinel(!brush.submodels && !brush.texinfo && !brush.surfaces &&
                   brush.numsubmodels == 0 && brush.numtexinfo == 0 && brush.numsurfaces == 0,
                   "native brush bindings retire after the native clear");
    check_sentinel(extra_brush->needload == 2 && !extra_brush->submodels && !extra_brush->texinfo &&
                   !extra_brush->surfaces, "extended brush bindings retire after GL cleanup");
    check_sentinel(studio.submodels == &submodel && studio.texinfo == &texinfo && studio.cache.data == &studio,
                   "live Studio sequence, texture and primary cache ownership survive clear");
    check_sentinel(permanent.submodels == &submodel && permanent.texinfo == &texinfo && permanent.needload == 3,
                   "native permanent brush bindings survive clear");
    check_sentinel(retired_surface[23] == 123 && extra_sprite->needload == 2 && !extra_sprite->cache.data,
                   "extended sprite retirement does not read or write BSP display lists");
    check_sentinel(extra->needload == 2 && bind_lazy_model(1, extra->name) == extra && extra->needload == 1,
                   "native lazy branch reserves a reconnected extension slot");
    const auto* next = find_model(1, "models/after-binding.mdl");
    check_sentinel(next != extra && !std::strcmp(extra->name, "models/network-lazy.mdl"),
                   "extension recycling skips the bound slot");
    check_sentinel(next == &brush && !next->submodels && !next->texinfo && !next->surfaces,
                   "extended registration reuses the native brush slot without stale BSP data");
    extra->needload = 0;
    check_sentinel(bind_lazy_model(1, extra->name) == extra && extra->needload == 0,
                   "lazy registration preserves a loaded model");

    reset_client();
    brush = permanent;
    brush.needload = 0;
    clear_models_original = [] { originals[3].needload = 2; };
    clear_models();
    clear_models_original = original_clear;
    check_sentinel(find_model(1, "models/stock.mdl") == &brush &&
                   !brush.submodels && !brush.texinfo && !brush.surfaces,
                   "legacy allocator can recycle a retired brush for Studio without borrowing BSP data");
    sprite.needload = 2;
    check_sentinel(find_model(1, "sprites/stock.spr") == &sprite,
                   "ordinary connections use the original allocator");
    sprite.needload = 2;
    check_sentinel(bind_lazy_model(1, sprite.name) == &sprite && sprite.needload == 2,
                   "ordinary connections keep the original lazy registration state");
    lazy_players = nullptr;
    find_model_original = nullptr;
    models_by_name.clear();
    reusable_models.clear();
    extra_models.clear();
    extra_model_indices.clear();
    original_models = nullptr;
    original_crcs = nullptr;
    original_model_count = nullptr;
}

// The reviewed precache CALL keeps the engine's eager Mod_ForName(name, 0, 1)
// unless this admission was SHA-verified and the name is a player model; then
// it takes the engine's own lazy registration, Mod_FindName(1, name).
void lazy_precache_tests() {
    static int eager, found;
    static model_t eager_model{}, lazy_model{};
    static cvar_t toggle{};
    const auto check = [&](bool value) { ++sentinel_checks; if (!value) { ++sentinel_failures; std::cerr << "lazy precache check " << sentinel_checks << '\n'; } };
    reset_client();
    precache_for_name = [](const char*, int crash, int crc) -> model_t* {
        if (crash != 0 || crc != 1) throw std::runtime_error("changed eager precache arguments");
        ++eager; return &eager_model;
    };
    find_model_original = [](int crc, const char*) -> model_t* {
        if (crc != 1) throw std::runtime_error("changed lazy precache arguments");
        ++found; return &lazy_model;
    };
    const char* player = "models/player/csol7/csol7.mdl";
    lazy_players = &toggle; toggle.value = 1;
    eager = found = 0;
    // Ordinary server, or a manifest that was not verified: stock eager load.
    check(precache_model(player, 0, 1) == &eager_model && eager == 1 && found == 0 && deferred_models == 0);
    valid_manifest();
    check(extended && !sync_verified);
    check(precache_model(player, 0, 1) == &eager_model && eager == 2 && deferred_models == 0);
    sync_verified = true;
    models_by_name["models/player/csol7/csol7.mdl"] = &lazy_model;
    check(precache_model(player, 0, 1) == &lazy_model && eager == 2 && deferred_models == 1);
    check(precache_model("MODELS/PLAYER/CSOL7/CSOL7.MDL", 0, 1) == &lazy_model && eager == 2 && deferred_models == 2);
    // Everything that is not a player model stays eager in the same admission.
    for (const char* name : {"models/v_ak47.mdl", "models/player.mdl", "models/player/loose.mdl",
                             "models/monster/boss/boss.mdl", "sprites/player/a/a.spr"})
        check(precache_model(name, 0, 1) == &eager_model);
    check(eager == 7 && deferred_models == 2);
    toggle.value = 0;
    check(precache_model(player, 0, 1) == &eager_model && eager == 8 && deferred_models == 2);
    toggle.value = 1; lazy_players = nullptr;
    check(precache_model(player, 0, 1) == &eager_model && eager == 9);
    lazy_players = &toggle;
    // A new connection starts unverified again and reports no stale count.
    reset_client();
    check(!sync_verified && deferred_models == 0 && !extended);
    check(precache_model(player, 0, 1) == &eager_model && eager == 10 && found == 0);
    models_by_name.clear();
    lazy_players = nullptr; precache_for_name = nullptr; find_model_original = nullptr;
}

void native_download_gate_tests() {
    static unsigned calls, gates;
    static bool defer, clear_during_start, last_null;
    static int last_upload;
    static std::string last_message;
    unsigned checks{};
    const auto check = [&](bool value) { ++checks; assert(value); };
    const auto original = start_download_original;
    start_download_original = [](const char* message, int upload) {
        ++calls; last_upload = upload; last_null = message == nullptr;
        if (clear_during_start) reset_client();
        // Read after reentrant cancellation, as the native downloader can
        // disconnect while this call still borrows its argument.
        last_message = message ? message : "";
    };
    reset_client();
    check(!native_download_pending() && !resume_native_download());
    start_download("native", 0);
    check(calls == 1 && last_upload == 0 && last_message == "native");
    set_native_download_gate([] { ++gates; return defer; });
    start_download("not deferred", 0);
    check(calls == 2 && gates == 1 && !native_download_pending());

    defer = true;
    std::string temporary = "download after frame";
    start_download(temporary.c_str(), 0);
    temporary.assign("caller buffer reused");
    check(calls == 2 && gates == 2 && native_download_pending());
    start_download("spray upload", 1);
    check(calls == 3 && gates == 2 && last_upload == 1 && last_message == "spray upload");
    check(native_download_pending());
    // Changing the gate cannot let a second normal request overtake the first.
    defer = false;
    bool rejected{};
    try { start_download("overlap", 0); }
    catch (const std::runtime_error&) { rejected = true; }
    check(rejected && calls == 3 && native_download_pending());
    check(resume_native_download());
    check(calls == 4 && gates == 2 && last_upload == 0 && last_message == "download after frame");
    check(!native_download_pending() && !resume_native_download());

    defer = true;
    start_download(nullptr, 0);
    check(calls == 4 && native_download_pending());
    check(resume_native_download() && calls == 5 && last_null);
    start_download("cancel", 0);
    reset_client();
    check(!native_download_pending() && !resume_native_download() && calls == 5);
    start_download("reentrant disconnect", 0);
    clear_during_start = true;
    check(resume_native_download());
    check(calls == 6 && last_message == "reentrant disconnect" && !native_download_pending());
    check(!resume_native_download() && calls == 6);
    clear_during_start = false;
    set_native_download_gate(nullptr);
    start_download("restored", 0);
    check(calls == 7 && last_message == "restored" && !native_download_pending());
    start_download_original = original;
    std::cout << "native download gate: " << checks << " checks, 0 failures\n";
}

void manifest_ack_tests() {
    static int state, uploading, demo, local_server, sends, prediction_checks, received, last_ack;
    int channel{};
    std::array<byte, 5> post{};
    const DWORD redirect = DWORD(send_after_packets) - DWORD(post.data()) - 5;
    post[0] = 0xe8;
    std::memcpy(post.data() + 1, &redirect, sizeof(redirect));
    manifest_network = {
        [](void*, int, byte*) { ++sends; last_ack = received; },
        [] { ++prediction_checks; },
        &channel, post.data(), &state, &uploading, &demo, &local_server
    };
    connection_hooks_ready = true;
    connection_owner_thread = GetCurrentThreadId();
    clear_client_original = [] { return 0; };
    disconnect_original = [] {};
    unsigned checks{};
    const auto check = [&](bool result) {
        ++checks;
        assert(result);
    };
    const auto begin = [&] {
        reset_client();
        receiving = true;
        manifest_version = goldcraft::resource_sync::manifest_version;
        state = 3;
        uploading = demo = local_server = sends = prediction_checks = received = last_ack = 0;
    };
    const auto send = [&] { send_before_packets(&channel, 0, nullptr); };

    begin();
    send();
    check(sends == 0);
    ++received;
    send_after_packets();
    check(sends == 1 && last_ack == 1 && prediction_checks == 1 && manifest_ack_sends == 1);
    send_after_packets();
    check(sends == 1 && prediction_checks == 2);

    begin();
    send();
    ++received;
    receiving = false;
    send_after_packets();
    check(sends == 1 && last_ack == 1 && manifest_ack_sends == 1);

    begin();
    send();
    clear_client();
    state = 3;
    send_after_packets();
    check(sends == 0 && prediction_checks == 1);
    begin();
    send();
    disconnect();
    state = 3;
    send_after_packets();
    check(sends == 0 && prediction_checks == 1);
    begin();
    send();
    state = 5;
    send_after_packets();
    check(sends == 0 && prediction_checks == 1);

    begin();
    send(); // The previous outer frame unwound before the after-read call.
    send();
    send_after_packets();
    check(sends == 1 && prediction_checks == 1);

    for (const auto blocked : {&uploading, &demo, &local_server}) {
        begin();
        *blocked = 1;
        send();
        ++received;
        send_after_packets();
        check(sends == 1 && last_ack == 0 && prediction_checks == 1 && manifest_ack_sends == 0);
    }
    for (const auto version : {0u, unsigned(goldcraft::precache::version)}) {
        begin();
        manifest_version = version;
        send();
        ++received;
        send_after_packets();
        check(sends == 1 && last_ack == 0 && prediction_checks == 1 && manifest_ack_sends == 0);
    }
    begin();
    send_before_packets(nullptr, 0, nullptr); // Different native channel.
    send_before_packets(&channel, 1, post.data());
    send_after_packets();
    check(sends == 2 && manifest_ack_sends == 0);
    begin();
    post[0] = 0x90; // Missing post-read branch must not suppress a send.
    send();
    check(sends == 1 && !pending_manifest_send);
    reset_client();
    manifest_network = {};
    std::cout << "resource manifest send order: " << checks << " checks, 0 failures\n";
}

void native_file_slice_tests() {
    static unsigned calls, finishes, queries;
    static bool miss, empty, cancelled;
    static int state;
    static resource_t head, nodes[5];
    int zero{};
    const auto original = start_download_original;
    manifest_network.state = &state;
    manifest_network.uploading = manifest_network.demo = manifest_network.local_server = &zero;
    connection_owner_thread = GetCurrentThreadId();
    connection_hooks_ready = true;
    const auto begin = [&] {
        native_precache = {};
        native_precache.phase = NativePrecachePhase::arming;
        sound_query_retiring = false;
        extended = sync_verified = true;
        receiving = false;
        state = 3;
        calls = finishes = queries = 0;
        miss = empty = cancelled = false;
        needed = &head;
        resources.clear();
        head.pNext = nodes;
        for (unsigned i = 0; i < 5; ++i) {
            nodes[i] = {};
            nodes[i].pNext = i < 4 ? nodes + i + 1 : &head;
            resources.push_back(nodes + i);
        }
    };
    start_download_original = [](const char*, int) {
        ++calls;
        unsigned missingBytes{};
        for (auto* p = head.pNext; p != &head; p = p->pNext) {
            if (slicing_file_checks) {
                p = next_file_in_slice(p, missingBytes);
                if (!p) return;
            }
            ++queries;
            if (cancelled) { retire_connection(); return; }
            if (p == nodes+2 && (miss || empty)) {
                p->ucFlags |= RES_WASMISSING;
                missingBytes += empty ? 0u : 128u;
            }
            // Deterministically expire after one native decision.
            native_precache.deadline = PrecacheClock::time_point::min();
        }
        state = 4;
        ++finishes;
    };
    begin();
    start_download(nullptr, 0);
    assert(queries == 1 && calls == 1 && !finishes);
    auto progress = native_precache_progress();
    assert(progress.connection && progress.checkingFiles && progress.completed == 1 && progress.total == 5);
    for (unsigned i = 1; i < 5; ++i) advance_native_precache();
    assert(calls == 5 && queries == 5 && finishes == 1 && !native_precache_progress().connection);
    for (int zeroSize = 0; zeroSize < 2; ++zeroSize) {
        begin();
        start_download(nullptr, 0);
        miss = !zeroSize;
        empty = zeroSize;
        advance_native_precache();
        advance_native_precache();
        assert(calls == 3 && queries == 5 && finishes == 1 && (nodes[2].ucFlags & RES_WASMISSING));
    }
    begin();
    start_download(nullptr, 0);
    head.pNext = nodes + 2; // Relinked list takes the complete native path from its current head.
    advance_native_precache();
    assert(queries == 4 && calls == 2 && finishes == 1);
    begin();
    start_download(nullptr, 0);
    cancelled = true;
    advance_native_precache();
    assert(queries == 2 && !finishes && !native_precache_progress().connection);
    advance_native_precache();
    assert(calls == 2);
    begin();
    start_download(nullptr, 0);
    while (native_precache_progress().connection) advance_native_precache();
    assert(queries == 5 && finishes == 1); // Reconnect starts with the first node.
    begin();
    extended = sync_verified = false;
    start_download(nullptr, 0);
    assert(calls == 1 && queries == 5 && finishes == 1 && !native_precache.fileSlices);
    begin();
    start_download(nullptr, 1);
    assert(calls == 1 && queries == 5 && finishes == 1 && !native_precache.fileSlices);
    resources.clear();
    extended = sync_verified = false;
    needed = nullptr;
    manifest_network = {};
    native_precache = {};
    start_download_original = original;
    std::cout << "native file slices: present, missing, empty, relink, cancel, reconnect, stock, upload passed" << std::endl;
}

int main(int argc, char** argv) {
    metahook_api_t fake_api{};
    fake_api.WriteDWORD = [](void* address, DWORD value) { std::memcpy(address, &value, 4); };
    fake_api.WriteMemory = [](void* address, void* value, DWORD size) -> DWORD {
        std::memcpy(address, value, size); return size;
    };
    api = &fake_api;
    read_count = &cursor; bad_read = &truncated;
    consistency_count = &consistency; force_consistency = &force;
    start_bits = begin_bits; end_bits = finish_bits; read_bits = bits;
    parse_resources_original = legacy_resources;
    loading_text = [](const char*) {};
    start_download_original = [](const char*, int) { ++downloads; };
    host_error = parse_error;
    gEngfuncs.Con_Printf = diagnostic;
    client_media_enabled = true;

    std::array<model_t*, 512> stock_models{};
    std::array<Sound*, 512> stock_sounds{};
    legacy_model_precache = stock_models.data(); legacy_sound_precache = stock_sounds.data();
    DWORD model_operand = DWORD(stock_models.data()), sound_operand = DWORD(stock_sounds.data()) + 4;
    table_patches = {{&model_operand, Table::models, 0}, {&sound_operand, Table::sounds, 4}};
    DWORD sound_end = DWORD(stock_sounds.data() + stock_sounds.size());
    sound_end_patch = &sound_end; legacy_sound_end = sound_end;
    DWORD consistency_table = 0x12345678;
    consistency_table_patch = &consistency_table; legacy_consistency_table = consistency_table;
    byte consistency_bits = 12;
    consistency_bits_patch = &consistency_bits; legacy_consistency_bits = consistency_bits;
    std::array<DWORD, 5> limits{512, 512, 512, 512, 512};
    for (size_t i = 0; i < limits.size(); ++i) model_limits[i] = &limits[i];
    std::array<byte, 5> code{0xE8, 1, 2, 3, 4};
    const auto original_code = code;
    const std::array<byte, 4> replacement{9, 8, 7, 6};
    prepare_patch(code.data() + 1, replacement.data(), unsigned(replacement.size()));
    assert(code == original_code && !extended); // Installation stays inert.
    if (argc == 3 && std::string_view(argv[1]) == "--transport") {
        resource_transport_tests(argv[2]);
        return 0;
    }
    if (argc > 1) {
        model_terminator_tests(model_operand, limits);
        std::cout << "model terminator: " << sentinel_checks << " checks, " << sentinel_failures << " failures\n";
        return sentinel_failures ? 1 : 0;
    }

    load_packet({{120, 12}, {0xFFFFFFFF, 32}}); parse_resources();
    assert(native_parses == 1 && native_count == 120 && !extended && downloads == 0);
    assert(code == original_code && model_operand == DWORD(stock_models.data()));
    load_packet({{4095, 12}, {0xFFFFFFFF, 32}}); parse_resources();
    assert(native_parses == 2 && native_count == 4095 && !extended);
    // A truncated lookahead must leave error handling to the original parser.
    load_packet({{4095, 12}}); parse_resources();
    assert(native_parses == 3 && native_count == 4095 && !extended);

    bool rejected = false;
    try { valid_manifest(); } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected && !extended && code == original_code); // No mid-session switch.
    reset_client();

    load_packet({{goldcraft::precache::marker, 12}, {goldcraft::precache::magic, 32}, {255, 8}});
    rejected = false;
    try { parse_resources(); } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected && !extended && code == original_code);
    client_media_enabled = false;
    rejected = false;
    try { valid_manifest(); } catch (const std::runtime_error&) { rejected = true; }
    assert(rejected && !extended && code == original_code);
    client_media_enabled = true;

    valid_manifest();
    assert(extended && !receiving && downloads == 1 && native_parses == 3);
    assert(std::equal(replacement.begin(), replacement.end(), code.begin() + 1));
    assert(model_operand == DWORD(models.data()) && consistency_bits == 32);
    models.resize(70001); sounds.resize(70001); update_tables();
    assert(model_operand == DWORD(models.data()) && sound_operand == DWORD(sounds.data()) + 4);
    assert(limits[0] == 70000 && sound_end == DWORD(sounds.data() + sounds.size()));
    clear_client_original = []() -> int {
        assert(extended); // Old connection cleanup precedes restoration.
        return 17;
    };
    assert(clear_client() == 17);
    assert(!extended && code == original_code && model_operand == DWORD(stock_models.data()));
    assert(sound_operand == DWORD(stock_sounds.data()) + 4 && sound_end == legacy_sound_end);
    assert(consistency_table == legacy_consistency_table && consistency_bits == 12);
    assert(limits == (std::array<DWORD, 5>{512, 512, 512, 512, 512}));
    assert(models.size() == 513 && sounds.size() == 512 && manifest_total == 0);

    load_packet({{180, 12}}); parse_resources();
    assert(native_parses == 4 && native_count == 180 && !extended && code == original_code);
    reset_client();
    valid_manifest(); // Ordinary -> extended -> ordinary -> extended.
    assert(extended && downloads == 2);
    disconnect_original = []() { assert(extended); };
    disconnect();
    assert(!extended && code == original_code && consistency_bits == 12 && resources.empty());
    reset_client(); // Repeated teardown is idempotent.
    assert(!extended && code == original_code && model_capacity() == 512);
    client_read_short = []() { return -1; };
    assert(read_brass_model() == -1); // Stock signed READ_SHORT semantics.
    std::cout << "Production native/extended parser routing and byte-exact teardown passed\n";
    model_terminator_tests(model_operand, limits);
    std::cout << "model terminator: " << sentinel_checks << " checks, " << sentinel_failures << " failures\n";
    capability_readiness_tests();
    resource_sync_tests();
    model_owner_tests();
    std::cout << "model ownership: total " << sentinel_checks << " checks, " << sentinel_failures << " failures\n";
    native_download_gate_tests();
    model_slot_identity_tests();
    lazy_precache_tests();
    std::cout << "lazy precache: total " << sentinel_checks << " checks, " << sentinel_failures << " failures\n";
    manifest_ack_tests();
    native_file_slice_tests();
    return sentinel_failures ? 1 : 0;
}
