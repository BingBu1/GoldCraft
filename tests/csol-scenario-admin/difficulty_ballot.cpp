// SPDX-License-Identifier: GPL-3.0-or-later
// Execute the compiled Pawn plugin with a controlled game clock and AMXX menu state.
#define main legacy_scenario_admin_main
#include "pawn.cpp"
#undef main
#include <array>
#include <bit>
#include <cmath>

namespace ballot_test
{
constexpr int MenuId = 37;
struct Player
{
    int userid{}, menu{}, keys{}, deliveries{};
    bool joined{true}, bot{}, hltv{};
    std::string text;
};
struct Host : Context
{
    std::array<Player, 33> players;
    float now{100};
    bool task{}, hook{};
    int restores{};
    std::string command, choose, tick, notice, cooldown;
};
Host* host;
cell Bits(float value) { return std::bit_cast<cell>(value); }
float Number(cell value) { return std::bit_cast<float>(value); }
cell AMX_NATIVE_CALL Clock(AMX*, cell*) { return Bits(host->now); }
cell AMX_NATIVE_CALL WallTime(AMX*, cell*) { return 100000 + static_cast<cell>(host->now); }
cell AMX_NATIVE_CALL LoadCooldown(AMX* amx, cell* p) { return Write(amx, p[2], host->cooldown, p[3]); }
cell AMX_NATIVE_CALL SaveCooldown(AMX* amx, cell* p) { host->cooldown = Read(amx, p[2]); return 1; }
cell AMX_NATIVE_CALL Clamp(AMX*, cell* p) { return std::clamp(p[1], p[2], p[3]); }
cell AMX_NATIVE_CALL ToFloat(AMX*, cell* p) { return Bits(static_cast<float>(p[1])); }
cell AMX_NATIVE_CALL Plus(AMX*, cell* p) { return Bits(Number(p[1]) + Number(p[2])); }
cell AMX_NATIVE_CALL Minus(AMX*, cell* p) { return Bits(Number(p[1]) - Number(p[2])); }
cell AMX_NATIVE_CALL Compare(AMX*, cell* p) { return (Number(p[1]) > Number(p[2])) - (Number(p[1]) < Number(p[2])); }
cell AMX_NATIVE_CALL Round(AMX*, cell* p)
{
    if (p[2] != 2) throw std::runtime_error("expected floatround_ceil");
    return static_cast<cell>(std::ceil(Number(p[1])));
}
cell AMX_NATIVE_CALL ArraySet(AMX* amx, cell* p)
{
    std::fill_n(Addr(amx, p[1]), p[3], p[2]);
    return 1;
}
cell AMX_NATIVE_CALL Hook(AMX*, cell*)
{
    host->hook = true;
    return 17;
}
cell AMX_NATIVE_CALL UnexpectedOpening(AMX*, cell*)
{
    throw std::runtime_error("unexpected access to the round opening hook");
}
cell AMX_NATIVE_CALL RegisterCommand(AMX* amx, cell* p)
{
    Check(Read(amx, p[1]) == "csol_difficulty_vote" && p[3] == -1, "ordinary player can start a vote");
    host->command = Read(amx, p[2]); return 1;
}
cell AMX_NATIVE_CALL RegisterId(AMX*, cell*) { return MenuId; }
cell AMX_NATIVE_CALL RegisterKeys(AMX* amx, cell* p)
{
    Check(p[1] == MenuId && p[2] == 127, "only the seven rank keys are registered");
    host->choose = Read(amx, p[3]); return 1;
}
cell AMX_NATIVE_CALL Task(AMX* amx, cell* p)
{
    Check(!host->task && Number(p[1]) == .25f && Read(amx, p[6]) == "b", "one repeating vote task");
    host->tick = Read(amx, p[2]); host->task = true; return 1;
}
cell AMX_NATIVE_CALL StopTask(AMX*, cell*) { host->task = false; return 1; }
cell AMX_NATIVE_CALL Online(AMX*, cell* p) { return host->players.at(p[1]).userid != 0; }
cell AMX_NATIVE_CALL Bot(AMX*, cell* p) { return host->players.at(p[1]).bot; }
cell AMX_NATIVE_CALL Proxy(AMX*, cell* p) { return host->players.at(p[1]).hltv; }
cell AMX_NATIVE_CALL Joining(AMX*, cell* p) { return !host->players.at(p[1]).joined; }
cell AMX_NATIVE_CALL Userid(AMX*, cell* p) { return host->players.at(p[1]).userid; }
cell AMX_NATIVE_CALL CurrentMenu(AMX* amx, cell* p)
{
    const auto& player = host->players.at(p[1]);
    *Addr(amx, p[2]) = player.menu; *Addr(amx, p[3]) = player.keys; return 1;
}
cell AMX_NATIVE_CALL Show(AMX* amx, cell* p)
{
    auto& player = host->players.at(p[1]);
    player.keys = p[2]; player.menu = player.keys ? MenuId : 0;
    player.text = Read(amx, p[3]); ++player.deliveries;
    if (player.keys)
        Check(p[4] == -1 && !(player.keys & (1 << 9)) && Read(amx, p[5]) == "CSOL Difficulty Ballot",
            "ballot has correct menu identity, permanent display and no exit key");
    return 1;
}
cell AMX_NATIVE_CALL CvarPointer(AMX* amx, cell* p) { return Read(amx, p[1]) == "csol_scenario_difficulty"; }
cell AMX_NATIVE_CALL Submit(AMX* amx, cell* p)
{
    if (!Request(amx, p)) return 0;
    host->cvars[1] = std::to_string(host->pending); return 1;
}
cell AMX_NATIVE_CALL Restore(AMX* amx, cell* p) { ++host->restores; return SetCvar(amx, p); }
cell AMX_NATIVE_CALL Notice(AMX* amx, cell* p) { host->notice = Read(amx, p[3]); return 1; }

struct Ballot
{
    Host h;
    std::vector<unsigned char> memory = bytecode;
    AMX amx{};
    cell* published{};
    explicit Ballot(int mode = 2, std::string cooldown = {})
    {
        host = &h; context = &h; h.mode = mode; h.cooldown = std::move(cooldown);
        const auto size = reinterpret_cast<const AMX_HEADER*>(memory.data())->stp;
        memory.resize(std::max(memory.size(), std::size_t(size)));
        if (amx_Init(&amx, memory.data())) throw std::runtime_error("AMX init");
        const AMX_NATIVE_INFO edges[]{
            {"get_gametime",Clock},{"get_systime",WallTime},{"get_localinfo",LoadCooldown},{"set_localinfo",SaveCooldown},
            {"clamp",Clamp},{"float",ToFloat},{"floatadd",Plus},{"floatsub",Minus},{"floatcmp",Compare},
            {"floatround",Round},{"arrayset",ArraySet},{"RegisterHookChain",Hook},
            {"DisableHookChain",UnexpectedOpening},{"get_member_game",UnexpectedOpening},
            {"register_clcmd",RegisterCommand},{"register_menuid",RegisterId},
            {"register_menucmd",RegisterKeys},{"set_task",Task},{"remove_task",StopTask},{"is_user_connected",Online},
            {"is_user_bot",Bot},{"is_user_hltv",Proxy},{"get_member_s",Joining},{"get_member",Joining},
            {"get_user_userid",Userid},{"get_user_menu",CurrentMenu},{"show_menu",Show},{"get_cvar_pointer",CvarPointer},
            {"csol_scenario_difficulty_request",Submit},{"set_pcvar_string",Restore},{"client_print",Notice},{nullptr,nullptr}
        };
        amx_Register(&amx, edges, -1); amx_Register(&amx, natives, -1);
        if (amx_Register(&amx, nullptr, 0)) throw std::runtime_error("unbound vote native");
        cell address{};
        if (amx_FindPubVar(&amx, "MaxClients", &address)) throw std::runtime_error("missing MaxClients");
        *Addr(&amx, address) = 32;
        if (amx_FindPubVar(&amx, "csol_difficulty_ballot_map", &address)) throw std::runtime_error("missing menu state");
        published = Addr(&amx, address);
        Call("plugin_init");
    }
    ~Ballot() { amx_Cleanup(&amx); host = nullptr; context = nullptr; }
    void Call(const std::string& name, std::initializer_list<cell> args = {})
    {
        int index{};
        if (amx_FindPublic(&amx, name.c_str(), &index)) throw std::runtime_error("missing " + name);
        for (auto arg = std::rbegin(args); arg != std::rend(args); ++arg) amx_Push(&amx, *arg);
        cell result{};
        if (auto error = amx_Exec(&amx, &result, index)) throw std::runtime_error(name + " AMX error " + std::to_string(error));
    }
    void Start(int slot = 1) { Call(h.command, {slot}); }
    void Tick(float time) { h.now = time; if (h.task) Call(h.tick); }
    void Choose(int slot, int rank)
    {
        auto& p = h.players.at(slot);
        if (p.menu == MenuId && (p.keys & (1 << (rank - 1))))
        {
            p.menu = 0; // AMXX consumes the displayed menu before executing its callback.
            Call(h.choose, {slot, rank - 1});
        }
    }
};

void Exercise()
{
    {
        Ballot v; v.h.active=0; v.h.maximum=0; v.h.pending=0;
        v.h.players[1].userid=1; v.Start();
        Check(!v.h.task && v.h.notice.find("经典难度") != std::string::npos &&
            !v.h.requests && !v.h.replays && !v.h.players[1].deliveries,
            "classic room rejects manual votes without starting or scheduling a ballot");
    }
    { Ballot v(1); Check(!v.h.hook && v.h.command.empty() && *v.published == -1, "ordinary CS has no difficulty ballot"); }
    {
        Ballot v(2, "100130"); v.h.players[1].userid = 1; v.Start();
        Check(!v.h.task, "a prior map's cooldown applies to manual requests");
        v.Tick(120);
        Check(!v.h.hook && !v.h.task && !v.h.players[1].deliveries && *v.published == 0 &&
            v.h.cooldown == "100130", "a new map never prompts or changes the previous cooldown");
        v.h.now = 130; v.Start();
        Check(v.h.task, "the first manual vote is allowed when the inherited cooldown expires");
        v.Tick(150); Check(v.h.cooldown == "100210", "only a manual result renews the cooldown");
    }
    {
        Ballot v; auto& players = v.h.players;
        players[1].userid = 10; players[2].userid = 11; players[2].joined = false;
        players[3].userid = 12; players[3].bot = true; players[4].userid = 13; players[4].hltv = true;
        Check(!v.h.hook && !v.h.task && !players[1].deliveries && *v.published == 0,
            "no automatic opening hook, task, or menu competes with the room grade");
        v.Start(2); Check(!v.h.task, "players still selecting a character cannot start a ballot");
        v.Start();
        Check(*v.published == v.h.map && players[1].keys == 63 &&
            players[1].text.find("20 秒") != std::string::npos, "manual ballot displays all allowed ranks");
        Check(!players[2].keys && !players[3].keys && !players[4].keys, "selection, bots and HLTV are skipped");
        v.Choose(1,3); players[2].joined = true; players[32].userid = 31; v.Tick(106.5f);
        Check(players[2].keys == 63 && players[32].text.find("14 秒") != std::string::npos &&
            players[2].text.find("困难    \\y1 票") != std::string::npos, "two late players see remaining time and live totals");
        players[1].menu = 0; int sent = players[1].deliveries;
        v.Tick(106.75f); Check(players[1].menu == MenuId && players[1].deliveries == sent + 1, "dismissed ballot is restored");
        v.Choose(1,3); v.Tick(107); v.Choose(1,4); v.Choose(2,4); v.Choose(32,3);
        v.Tick(108); Check(players[1].text.find("噩梦    \\y2 票") != std::string::npos &&
            players[1].text.find("困难    \\y1 票") != std::string::npos, "repeat and changed choices count once per player");
        v.Call("client_disconnected", {32}); players[32] = {}; players[32].userid = 99; v.Tick(109);
        Check(players[32].text.find("按数字键") != std::string::npos && players[32].text.find("困难    \\y0 票") != std::string::npos,
            "reused slot receives a fresh ballot and no old vote");
        v.h.now = 120; v.Choose(1,1); v.Tick(120);
        Check(!v.h.task && *v.published == 0 && !players[1].menu && !players[2].keys,
            "deadline closes the ballot for both the late keypress and visible menus");
        Check(v.h.replays == 1 && v.h.submissions == std::vector<std::pair<int,int>>{{v.h.map,4}},
            "deadline rejects the late vote and queues the winning map and rank once");
        Check(!v.h.hook && !v.h.task, "same-map replay has no automatic opening ballot");
        v.h.now = 179.9f; v.Start(2); Check(!v.h.task && v.h.notice.find("再次发起") != std::string::npos, "global cooldown applies to another player");
        v.h.now = 180; v.Start(2); Check(v.h.task && players[1].text.find("20 秒") != std::string::npos, "cooldown expires exactly sixty seconds after the result");
        v.Tick(200); Check(v.h.requests == 1 && v.h.replayRequests == 1 && v.h.notice.find("无人投票") != std::string::npos,
            "an empty ballot adds no difficulty or replay request");
    }
    {
        Ballot v; auto& players = v.h.players;
        v.h.cvars[1] = "04"; players[1].userid = 11; v.Start();
        Check(players[1].text.find("2. \\w维持当前难度（普通）    \\y0 票") != std::string::npos &&
            players[1].text.find("普通    ") == std::string::npos, "the active rank has one explicitly labeled keep choice");
        v.Choose(1, 3); v.Tick(101); v.Choose(1, 2);
        players[2].userid = 12; v.Tick(102);
        Check(players[1].text.find("已选 维持当前难度") != std::string::npos &&
            players[2].text.find("维持当前难度（普通）    \\y1 票") != std::string::npos &&
            players[2].text.find("困难    \\y0 票") != std::string::npos, "a late joiner sees the changed vote counted once");
        v.Choose(2, 2); v.Tick(120);
        Check(!v.h.requests && !v.h.replayRequests && !v.h.restores && v.h.pending == 4 &&
            v.h.cvars[1] == "04" && !players[1].menu && !players[2].menu &&
            v.h.notice.find("继续当前对局") != std::string::npos, "keep closes the manual ballot and preserves the pending difficulty");
        v.h.now = 179; v.Start(); Check(!v.h.task, "a keep result starts the usual cooldown");
        v.h.now = 180; v.Start(); Check(v.h.task, "a manual vote can start exactly one minute after keep");
        v.Choose(1, 4); v.Tick(200);
        Check(v.h.replays == 1 && v.h.requests == 1 && v.h.pending == 4, "a later vote for a different rank replays once");
    }
    {
        Ballot v; v.h.cvars[1] = "04";
        for (int id = 1; id <= 4; ++id) v.h.players[id].userid = id;
        v.Start();
        v.Choose(1, 2); v.Choose(2, 5); v.Choose(3, 3); v.Choose(4, 3);
        v.h.active = 5; v.Tick(120);
        Check(!v.h.requests && !v.h.replayRequests && v.h.pending == 4 && v.h.cvars[1] == "04" &&
            v.h.notice.find("维持当前难度") != std::string::npos,
            "keep follows an externally changed active rank and combines with explicit votes for it");
    }
    for (int active : {2, 6})
    {
        Ballot v; v.h.active = active; v.h.maximum = 7;
        v.h.players[1].userid = 1; v.h.players[2].userid = 2; v.Start(); v.Choose(1,2); v.Choose(2,6);
        v.Tick(120);
        Check(!v.h.requests && !v.h.replayRequests && v.h.pending == 4 && v.h.cvars[1] == "0" &&
            v.h.notice.find("维持当前难度") != std::string::npos, "a tie favors keep without changing the pending setting");
    }
    {
        Ballot v; v.h.active = 1; v.h.players[1].userid = 1; v.h.players[2].userid = 2;
        v.Start(); v.Choose(1,4); v.Choose(2,3);
        v.Tick(103); v.Start(2);
        v.Tick(119); Check(v.h.task && v.h.players[1].text.find("1 秒") != std::string::npos,
            "a second request during preparation does not extend the manual deadline");
        v.Tick(120); Check(!v.h.task && v.h.replays == 1 && v.h.pending == 3, "tie excluding active uses lowest tied rank");
    }
    {
        Ballot v; v.h.cvars[1] = "04"; v.h.replayPending = true; v.h.players[1].userid = 1;
        v.Start(); v.Choose(1,3); v.Tick(120);
        Check(v.h.restores == 1 && v.h.cvars[1] == "04" && !v.h.replays, "rejected replay restores the exact previous setting");
    }
    {
        Ballot v; v.h.players[1].userid = 1; v.Start(); v.Choose(1,3); ++v.h.map; v.Tick(120);
        Check(!v.h.requests && !v.h.replays, "a stale ballot cannot write into a different map");
    }
}
}
int main(int argc, char** argv)
{
    if (argc != 2) return 2;
    std::ifstream file(argv[1], std::ios::binary);
    bytecode.assign(std::istreambuf_iterator<char>(file), {});
    if (bytecode.size() < sizeof(AMX_HEADER)) return 2;
    try { ballot_test::Exercise(); }
    catch (const std::exception& error) { ++failures; std::cerr << error.what() << '\n'; }
    std::cout << "difficulty ballot checks=" << checks << " failures=" << failures << '\n';
    return failures != 0;
}
