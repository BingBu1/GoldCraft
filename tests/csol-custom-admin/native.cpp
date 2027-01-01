// SPDX-License-Identifier: GPL-3.0-or-later
// Real AMXX_Attach and registered DLL natives; no copied native implementation.
#include <Windows.h>
#include <amxxmodule.h>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdarg>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <stdexcept>
#include <string>

namespace
{
constexpr int AdminCfg = 1 << 7;
int checks{}, failures{}, ingame{1}, flags{AdminCfg}, alive{}, ingameCalls{}, flagCalls{}, aliveCalls{}, addrCalls{}, stringCalls{}, conversions{};
std::map<std::string, AMX_NATIVE> natives;
std::array<cell, 8192> memory;
AMX vm{};
void Check(bool ok, const char* text)
{ ++checks; if (!ok) { ++failures; std::cerr << "FAIL " << text << '\n'; } }
int AddNatives(const AMX_NATIVE_INFO* list)
{ for (; list && list->name; ++list) natives[list->name] = list->func; return 1; }
int IsIngame(int id) { ++ingameCalls; Check(id >= 1 && id <= 32, "module queries valid player index only"); return ingame; }
int Flags(int id) { ++flagCalls; Check(id >= 1 && id <= 32, "module flags query uses a valid slot"); return flags; }
int IsAlive(int) { ++aliveCalls; return alive; }
cell RealToCell(REAL value) { ++conversions; return std::bit_cast<cell>(value); }
REAL CellToReal(cell value) { ++conversions; return std::bit_cast<REAL>(value); }
cell* Address(AMX* amx, cell offset)
{
    ++addrCalls;
    if (amx != &vm || offset < 0 || offset % sizeof(cell) || std::size_t(offset / sizeof(cell)) >= memory.size())
        throw std::runtime_error("unexpected AMXX address boundary");
    return memory.data() + offset / sizeof(cell);
}
int SetString(AMX* amx, cell offset, const char* source, int length)
{
    ++stringCalls;
    auto* destination = Address(amx, offset);
    if (length < 0 || length > 4096 || destination + length >= memory.data() + memory.size())
        throw std::runtime_error("unexpected AMXX string boundary");
    const auto size = std::min<std::size_t>(std::strlen(source), length);
    for (std::size_t i = 0; i < size; ++i) destination[i] = static_cast<unsigned char>(source[i]);
    destination[size] = 0; return static_cast<int>(size);
}

int listenerRegistrations{}, livePopups{};
bool failRegistration{};
void Log(const char*, ...) {}
int RegisterForward(const char* name, ForwardExecType type, ...)
{
    std::va_list args;
    va_start(args,type);
    const int a=va_arg(args,int), b=va_arg(args,int), c=va_arg(args,int), end=va_arg(args,int);
    va_end(args);
    Check(!std::strcmp(name,"csol_enchant_popup") && type==ET_IGNORE &&
          a==FP_CELL && b==FP_CELL && c==FP_CELL && end==FP_DONE,
          "real forward registration declares slot, userid and hand");
    ++listenerRegistrations;
    return failRegistration ? -1 : 0; // forward index zero is valid
}
int ExecuteForward(int id,...)
{
    std::va_list args;
    va_start(args,id);
    const int slot=va_arg(args,int), userid=va_arg(args,int), hand=va_arg(args,int);
    va_end(args);
    Check(id==0 && slot==1 && userid==71 && hand==2, "popup invokes the matching forward with captured identity");
    ++livePopups;
    return 1;
}
int Unexpected() { throw std::runtime_error("unexpected AMXX callback outside the explicit SDK boundary"); }
void* Request(const char* name)
{
    if (!std::strcmp(name, "RegisterForward")) return reinterpret_cast<void*>(&RegisterForward);
    if (!std::strcmp(name, "ExecuteForward")) return reinterpret_cast<void*>(&ExecuteForward);
    if (!std::strcmp(name, "Log")) return reinterpret_cast<void*>(&Log);
    if (!std::strcmp(name, "AddNatives")) return reinterpret_cast<void*>(&AddNatives);
    if (!std::strcmp(name, "IsPlayerInGame")) return reinterpret_cast<void*>(&IsIngame);
    if (!std::strcmp(name, "GetPlayerFlags")) return reinterpret_cast<void*>(&Flags);
    if (!std::strcmp(name, "IsPlayerAlive")) return reinterpret_cast<void*>(&IsAlive);
    if (!std::strcmp(name, "GetAmxAddr")) return reinterpret_cast<void*>(&Address);
    if (!std::strcmp(name, "SetAmxString")) return reinterpret_cast<void*>(&SetString);
    if (!std::strcmp(name, "RealToCell")) return reinterpret_cast<void*>(&RealToCell);
    if (!std::strcmp(name, "CellToReal")) return reinterpret_cast<void*>(&CellToReal);
    return reinterpret_cast<void*>(&Unexpected);
}
template<class T> T Function(HMODULE module, const char* name)
{
    auto result = reinterpret_cast<T>(GetProcAddress(module, name));
    if (!result) throw std::runtime_error(std::string("missing export ") + name);
    return result;
}
std::string Text(int byteOffset)
{
    const auto* value = memory.data() + byteOffset / sizeof(cell);
    std::string output; while (*value) output += static_cast<char>(*value++); return output;
}
void RevokeFlags() { flags = 0; }
void RevokeIngame() { ingame = 0; }
void (*setUserid)(int){};
void ReuseSlot() { setUserid(72); }

void EnchantCases(HMODULE module, HMODULE provider)
{
    const auto loaded=Function<int (*)()>(module,"AMXX_PluginsLoaded");
    const auto unloading=Function<void (*)()>(module,"AMXX_PluginsUnloading");
    const auto available=Function<void (*)(int)>(provider,"SetAvailable");
    const auto setCallback=Function<void (*)(void (*)())>(provider,"SetUserIdCallback");
    const auto fire=Function<int (*)(int,int,int)>(provider,"FirePopup");
    const auto counter=Function<int (*)(int)>(provider,"Counter");
    const auto read=natives.at("csol_enchant_read"), label=natives.at("csol_enchant_label"),
        submit=natives.at("csol_enchant_action"), debug=natives.at("csol_enchant_debug");
    constexpr cell revision=cell(0xabcdef01u);
    cell state[]{4*sizeof(cell),1,71,2,4};
    cell text[]{4*sizeof(cell),24,2,128,47};
    cell order[]{8*sizeof(cell),1,71,2,revision,0,3,42,0};
    cell test[]{6*sizeof(cell),1,71,2,26,4,2};
    cell empty[]{0};
    for (auto native:{read,label,submit,debug})
        Check(!native(&vm,nullptr) && !native(&vm,empty),"all enchant natives validate argument byte counts");
    available(0);
    Check(!read(&vm,state) && !label(&vm,text) && !submit(&vm,order) && !debug(&vm,test),"missing enchant provider is unavailable");
    available(1); flags=0;
    memory.fill(0x5a5a5a5a);
    const cell expected[]{1,0,1,1,0,revision,2,5,31,42,53,18,4,6,16,18,2,74,24,2,0,14,60};
    Check(read(&vm,state)==1 && std::equal(std::begin(expected),std::end(expected),memory.begin()+1) &&
          memory[0]==cell(0x5a5a5a5a) && memory[24]==cell(0x5a5a5a5a),"exact 23-cell state with full revision and bounded output");
    state[3]=3;
    Check(!read(&vm,state) && counter(9)==1, "invalid hand rejected before provider");
    state[3]=2;
    Check(label(&vm,text)==1 && Text(128)=="定向破甲弹", "bounded UTF-8 label from MP provider");
    const int calls=stringCalls;
    for (int length:{0,3,128}) { text[4]=length; Check(!label(&vm,text) && stringCalls==calls,"name is never partially copied"); }
    text[4]=47;
    Check(submit(&vm,order)==1 && counter(11)==2 && !counter(12) && counter(13)==3 &&
          counter(14)==42 && !counter(15) && counter(16)==revision,"ordinary player can submit the exact displayed quote");
    order[7]=0; order[8]=1;
    Check(submit(&vm,order)==1 && counter(14)==0 && counter(15)==1,"ticket orders explicitly remove coin price");
    // The public preview action must relay the entire signed Pawn cell.
    // Test all valid IDs/modes on both hands, including every gap in the encoding.
    cell preview[]{8*sizeof(cell),1,71,1,revision,7,0,0,0};
    for (int hand : {1,2}) for (int value=-1; value<=160; ++value)
    {
        preview[3]=hand;
        preview[6]=value;
        const bool valid=(value>=33 && value<=58) || (value>=65 && value<=90) || (value>=97 && value<=122);
        const int prior=counter(10);
        Check(submit(&vm,preview)==int(valid) && counter(10)==prior+int(valid) &&
            (!valid || (counter(11)==hand && counter(12)==7 && counter(13)==value &&
                !counter(14) && !counter(15) && counter(16)==revision)),
            "only complete zero-cost preview values reach the provider");
    }
    for (int id : {25,26})
    {
        cell choice[]{8*sizeof(cell),1,71,1,revision,2,id,0,0};
        const int prior=counter(10);
        Check(submit(&vm,choice)==1 && counter(10)==prior+1 && counter(12)==2 && counter(13)==id,
            "both laser choices reach MP without changing IDs");
    }
    preview[6]=122;
    for (const auto& [index,value] : std::array<std::array<cell,2>,15>{{
        {0,7*sizeof(cell)}, {1,0}, {2,72}, {3,0}, {3,3}, {5,8}, {6,0x121}, {6,0x10021},
        {6,0x7fffffff}, {6,cell(0x80000021u)}, {6,cell(0x80000000u)}, {7,1}, {7,-1}, {8,1}, {8,2}}})
    {
        const cell saved=preview[index];
        const int prior=counter(10);
        preview[index]=value;
        Check(!submit(&vm,preview) && counter(10)==prior,
            "reject malformed, stale, truncated, priced and ticketed previews before submission");
        preview[index]=saved;
    }
    preview[4]=1;
    Check(!submit(&vm,preview) && counter(16)==1, "preview revision is passed verbatim for provider rejection");
    const int before=counter(10);
    for (const auto& fields : std::array<std::array<int,4>,12>{{
        {-1,0,0,0}, {7,0,0,0}, {0,0,42,0}, {0,1,42,1}, {1,0,0,1}, {2,27,0,0},
        {2,3,1,0}, {3,1,0,1}, {4,3,0,0}, {4,1,-1,0}, {5,2,0,0}, {6,0,1,0}}})
    {
        std::copy(fields.begin(), fields.end(), order+5);
        Check(!submit(&vm,order) && counter(10)==before,"malformed action or mixed currency does not reach MP");
    }
    order[5]=5; order[6]=1; order[7]=order[8]=0;
    Check(!submit(&vm,order) && !debug(&vm,test) && counter(10)==before && !counter(17),
          "ordinary players cannot access configuration or grants");
    for (auto callback:{RevokeFlags,RevokeIngame})
    {
        flags=AdminCfg; ingame=1; setCallback(callback);
        Check(!submit(&vm,order) && counter(10)==before,"revalidate ADMIN_CFG and player connection after userid callback");
        flags=AdminCfg; ingame=1;
        Check(!debug(&vm,test) && !counter(17),"grant denied if identity query revokes authority");
    }
    flags=AdminCfg; ingame=1; setCallback(ReuseSlot);
    Check(!submit(&vm,order) && counter(10)==before+1,"MP final check refuses a slot reused after native lookup");
    setCallback(nullptr);setUserid(71);
    Check(submit(&vm,order)==1 && counter(12)==5 && counter(13)==1,"authorized setting request forwarded");
    Check(debug(&vm,test)==1 && counter(18)==2 && counter(19)==26 && counter(20)==4 && counter(21)==2,"authorized full awakening grant");
    test[6]=0;
    Check(!debug(&vm,test) && counter(17)==1,"grant requires a valid branch at max level");
    test[3]=test[4]=test[5]=0;
    Check(debug(&vm,test)==1 && !counter(18) && !counter(19),"zero tuple reserved for generating one test core");

    Check(loaded()==AMXX_OK && listenerRegistrations==1 && fire(1,71,2)==1 && livePopups==1,"plugin load registers a working listener");
    ingame=0; fire(1,71,2); ingame=1; fire(0,71,2); fire(1,71,3); fire(1,0,2);
    Check(livePopups==1,"bad or disconnected recipients are ignored");
    unloading(); available(0);
    Check(!fire(1,71,2) && !read(&vm,state),"plugin unload removes listener and provider cache");
    available(1); failRegistration=true;
    Check(loaded()==AMXX_OK && listenerRegistrations==2 && !fire(1,71,2),"failed registration does not bind stale listener");
    unloading(); failRegistration=false;
    Check(loaded()==AMXX_OK && listenerRegistrations==3 && fire(1,71,2)==1 && livePopups==2,"fresh map may register a new listener");
    unloading();
}
}
int main(int argc, char** argv)
{
    static_assert(sizeof(void*) == 4 && sizeof(cell) == 4 && sizeof(REAL) == 4);
    if (argc != 3) return 2;
    HMODULE module{}, provider{};
    try
    {
        module = LoadLibraryA(argv[1]);
        if (!module) throw std::runtime_error("actual AMXX module LoadLibrary failed");
        const auto attach = Function<int (*)(PFN_REQ_FNPTR)>(module, "AMXX_Attach");
        const auto detach = Function<int (*)()>(module, "AMXX_Detach");
        Check(attach(Request) == AMXX_OK, "actual module attaches and registers real native addresses");
        const auto version = natives.at("csol_custom_api_version"), info = natives.at("csol_custom_info"),
            read = natives.at("csol_custom_read"), edit = natives.at("csol_custom_edit");
        cell noargs[]{0};
        cell infoArgs[]{6 * sizeof(cell), 4, 8, 12, 16, 128, 255};
        cell readArgs[]{11 * sizeof(cell), 1, 256, 63, 1024, 511, 20, 24, 28, 32, 36, 40};
        cell editArgs[]{5 * sizeof(cell), 1, 71, 17, 0, std::bit_cast<cell>(0.0f)};
        Check(version(&vm, noargs) == 0 && info(&vm, infoArgs) == 0 && read(&vm, readArgs) == 0,
            "missing MP provider keeps all read natives unavailable");
        Check(edit(&vm, editArgs) == -1, "missing provider cannot authorize a permanent edit");
        provider = LoadLibraryA(argv[2]);
        if (!provider) throw std::runtime_error("controlled MP provider LoadLibrary failed");
        const auto setAvailable = Function<void (*)(int)>(provider, "SetAvailable");
        const auto setStatusAvailable = Function<void (*)(int)>(provider, "SetStatusAvailable");
        setUserid = Function<void (*)(int)>(provider, "SetUserId");
        const auto setCallback = Function<void (*)(void (*)())>(provider, "SetUserIdCallback");
        const auto reset = Function<void (*)()>(provider, "ResetCounters");
        const auto count = Function<int (*)(int)>(provider, "Counter");
        const auto lastValue = Function<double (*)()>(provider, "LastValue");
        Check(version(&vm, noargs) == 0, "unavailable interface is not cached as success");
        setAvailable(1);
        Check(version(&vm, noargs) == 1, "exact GameplaySettings001 interface resolves when provider becomes ready");
        reset();
        Check(version(&vm, nullptr) == 0 && version(&vm, infoArgs) == 0, "version validates null and exact zero argc");
        Check(info(&vm, nullptr) == 0 && read(&vm, nullptr) == 0 && edit(&vm, nullptr) == -1,
            "all actual natives reject null argument blocks");
        for (auto native : {info, read})
            for (const cell bytes : {cell(0), cell(sizeof(cell)), cell(100 * sizeof(cell))})
            { cell wrong[]{bytes}; Check(native(&vm, wrong) == 0, "read natives reject incorrect argument byte counts before dereferencing"); }
        for (const cell bytes : {cell(0), cell(4 * sizeof(cell)), cell(6 * sizeof(cell))})
        { cell wrong[]{bytes}; Check(edit(&vm, wrong) == -1, "edit validates exact argument byte count"); }
        Check(count(0) == 0 && count(1) == 0 && count(2) == 0 && count(3) == 0,
            "malformed native arguments never enter provider methods");

        for (const cell length : {-1, 4097})
        {
            infoArgs[6] = length; Check(info(&vm, infoArgs) == 0, "info rejects invalid AMXX string length");
            readArgs[3] = length; Check(read(&vm, readArgs) == 0, "entry rejects invalid key length");
            readArgs[3] = 63; readArgs[5] = length; Check(read(&vm, readArgs) == 0, "entry rejects invalid comment length");
            readArgs[5] = 511;
        }
        Check(count(0) == 0 && count(1) == 0, "invalid output lengths are rejected before provider reads");
        infoArgs[6] = 255; memory.fill(0x5a5a5a5a);
        Check(info(&vm, infoArgs) == 1 && memory[1] == 17 && memory[2] == 3 && memory[3] == 1 && memory[4] == 1,
            "real native copies typed revision count busy and queued status");
        Check(Text(128) == "pending controlled save", "real SetAmxString writes the provider error text");
        infoArgs[6] = 0; memory[128 / 4] = 77;
        Check(info(&vm, infoArgs) == 1 && memory[128 / 4] == 0, "zero output length writes only its required terminator");
        infoArgs[6] = 4096; Check(info(&vm, infoArgs) == 1, "declared maximum output length is accepted");
        infoArgs[6] = 255; setStatusAvailable(0);
        Check(info(&vm, infoArgs) == 0 && Text(128) == "controlled store unavailable",
            "unavailable store preserves actual diagnostic without reporting readiness");
        setStatusAvailable(1);

        memory.fill(0x5a5a5a5a);
        Check(read(&vm, readArgs) == 1 && Text(256) == "midday_seconds" && Text(1024) == "持久配置受控说明",
            "real entry native writes bounded key and Chinese-capable explanation field");
        Check(memory[5] == 1 && std::bit_cast<float>(memory[6]) == 180 && std::bit_cast<float>(memory[7]) == 1 &&
            std::bit_cast<float>(memory[8]) == 86400 && memory[9] == 1 && memory[10] == 1,
            "numeric native ABI preserves integer type float value range map scope and available flag");
        readArgs[1] = 2;
        Check(read(&vm, readArgs) == 1 && memory[5] == 2 && memory[10] == 0, "unknown optional value remains unavailable rather than default success");
        readArgs[1] = -1;
        Check(read(&vm, readArgs) == 0, "provider entry refusal is retained"); readArgs[1] = 0;
        readArgs[3] = 2;
        memory[256 / 4 + 3] = 0x5a5a5a5a;
        Check(read(&vm, readArgs) == 1 && Text(256) == "ki" && memory[256 / 4 + 3] == cell(0x5a5a5a5a),
            "actual string output obeys caller maximum and does not overrun sentinel");
        readArgs[3] = 63;

        reset(); flags = 0;
        Check(edit(&vm, editArgs) == -1 && count(2) == 0 && count(3) == 0, "ordinary ingame player cannot enter persistent edit provider");
        flags = AdminCfg; ingame = 0;
        Check(edit(&vm, editArgs) == -1 && count(2) == 0 && count(3) == 0, "disconnected administrator cannot edit");
        ingame = 1; alive = 0;
        Check(edit(&vm, editArgs) == 1 && count(3) == 1 && aliveCalls == 0, "dead but ingame administrator may edit without an alive-only gate");
        Check(count(5) == 1 && count(6) == 71 && count(7) == 17 && count(8) == 0 && lastValue() == 0,
            "real native passes exact actor userid revision index and Float-to-double value");
        for (const cell actor : {0, -1, 33})
        { editArgs[1] = actor; const auto before = count(3); Check(edit(&vm, editArgs) == -1 && count(3) == before, "actor zero and invalid slots never acquire console authority"); }
        editArgs[1] = 1;
        for (const cell id : {0, -1, 72})
        { editArgs[2] = id; const auto before = count(3); Check(edit(&vm, editArgs) == -1 && count(3) == before, "zero negative and reused-slot userid cannot submit"); }
        editArgs[2] = 71; setUserid(0);
        Check(edit(&vm, editArgs) == -1, "provider engine identity zero cannot match a claimed live userid"); setUserid(71);

        for (auto callback : {RevokeFlags, RevokeIngame})
        {
            flags = AdminCfg; ingame = 1; setCallback(callback); const auto before = count(3);
            Check(edit(&vm, editArgs) == -1 && count(3) == before,
                "native rechecks permission and ingame after the engine userid callback");
        }
        setCallback(nullptr); flags = AdminCfg; ingame = 1; setUserid(71);
        setCallback(ReuseSlot); const auto beforeReuse = count(3);
        Check(edit(&vm, editArgs) == -4 && count(3) == beforeReuse + 1,
            "provider final identity guard rejects slot reuse after captured userid lookup");
        setCallback(nullptr); setUserid(71);
        editArgs[3] = 16;
        Check(edit(&vm, editArgs) == -2, "actual native preserves provider stale-revision status"); editArgs[3] = 17;
        editArgs[4] = 999;
        Check(edit(&vm, editArgs) == -1, "actual native preserves provider invalid-field status"); editArgs[4] = 0;
        for (float number : {std::numeric_limits<float>::quiet_NaN(), std::numeric_limits<float>::infinity(), -std::numeric_limits<float>::infinity()})
        {
            editArgs[5] = std::bit_cast<cell>(number);
            Check(edit(&vm, editArgs) == -1 && !std::isfinite(lastValue()),
                "nonfinite Float reaches the authoritative provider and its explicit rejection is retained");
        }
        editArgs[5] = std::bit_cast<cell>(1.125f);
        Check(edit(&vm, editArgs) == 1 && lastValue() == 1.125, "finite Float is converted exactly to double for provider validation");

        EnchantCases(module,provider);
        Check(detach() == AMXX_OK, "actual module detach succeeds");
        setAvailable(0);
        Check(attach(Request) == AMXX_OK && version(&vm, noargs) == 0,
            "detach clears cached settings provider before reattach");
        Check(info(&vm, infoArgs) == 0 && read(&vm, readArgs) == 0 && edit(&vm, editArgs) == -1,
            "reattached module cannot use unavailable cached provider");
        Check(detach() == AMXX_OK, "second detach succeeds");
        Check(addrCalls > 0 && stringCalls > 0 && ingameCalls > 0 && flagCalls > 0 && conversions > 0,
            "actual DLL consumed the matched explicit AMXX callback boundaries");
    }
    catch (const std::exception& error) { ++failures; std::cerr << "EXCEPTION " << error.what() << '\n'; }
    if (module) FreeLibrary(module);
    if (provider) FreeLibrary(provider);
    std::cout << "checks=" << checks << " failures=" << failures << '\n';
    return failures ? 1 : 0;
}
