// SPDX-License-Identifier: GPL-3.0-or-later
// Real shared message/pool/draw TU; include all existing B3/monster checks.
#define CSOL_BALROG_PARTICLE_NO_MAIN
#include "particle.cpp"
#undef CSOL_BALROG_PARTICLE_NO_MAIN
#include "../../native/csol/weapons/balrog7_blast.hpp"

namespace b7_test
{
using namespace test;
namespace b7 = csol::balrog7_particles;
namespace blast = csol::balrog7_blast;
constexpr std::string_view Normal =
    "737072697465732f62616c726f67637269746963616c2e7370720000005a004cffce0100000000f00001000ad7233c0000403f30000000001905e6ffd2d200000000000020420000000000006040000040400000000000000000";
model_t b7Models[2];
decltype(engine.pfnSPR_Load) previousLoad{};
decltype(engine.GetSpritePointer) previousModel{};
decltype(triangles.SpriteTexture) previousBind{};
static_assert(sizeof(EmitterData) == sizeof(std::variant<spark::Emitter, smoke::Emitter, sliding::Emitter, meteor::Emitter>));
static_assert(sizeof(ParticleData) == sizeof(std::variant<std::monostate, spark::Particle, smoke::Particle, SlidingParticle, meteor::Particle>));
static_assert(std::is_trivially_copyable_v<b7::Emitter>);

std::vector<std::uint8_t> Blue(const std::vector<std::uint8_t>& normal)
{
    const auto path = b7::Sprites[1];
    std::vector<std::uint8_t> bytes(path.begin(), path.end());
    bytes.insert(bytes.end(), normal.begin() + b7::Sprites[0].size(), normal.end());
    return bytes;
}
void FreshB7()
{
    bcs_test::FreshBcs();
    balrog7Emitted = 0;
    for (auto& model : b7Models) { model = {}; model.type = mod_sprite; model.numframes = 1; }
    previousLoad = engine.pfnSPR_Load;
    previousModel = engine.GetSpritePointer;
    previousBind = triangles.SpriteTexture;
    engine.pfnSPR_Load = [](const char* path)
    {
        if (std::string_view(path) == b7::Sprites[0] || std::string_view(path) == b7::Sprites[1])
        {
            ++loadCalls; ResetCallback("load");
            return std::string_view(path) == b7::Sprites[0] ? 20 : 21;
        }
        return previousLoad(path);
    };
    engine.GetSpritePointer = [](int handle) -> const model_t*
    {
        if (handle == 20 || handle == 21)
        {
            ++modelCalls; ResetCallback("model");
            return noModel ? nullptr : &b7Models[handle - 20];
        }
        return previousModel(handle);
    };
    triangles.SpriteTexture = [](model_t* model, int frame)
    {
        if (model == &b7Models[0] || model == &b7Models[1])
        {
            binds.push_back({model == &b7Models[0] ? 20 : 21, frame});
            ResetCallback("sprite"); return 1;
        }
        return previousBind(model, frame);
    };
}
b7::Particle Active()
{
    b7::Particle result;
    unsigned count{};
    auto visit = [&](const Slot& slot)
    {
        if (const auto* p = std::get_if<B7Particle>(&slot.particle)) { result = p->value; ++count; }
    };
    particlePool.VisitActive(visit);
    Check(count == 1, "one B7 particle in real ordinary pool");
    return result;
}
void Cases()
{
    const auto normal = bcs_test::Decode(Normal), blue = Blue(normal);
    for (const auto* source : {&normal, &blue})
    {
        Check(b7::Read(*source).has_value(), "proved normal or blue B7 wire recognized");
        Check(!bcs::Read(*source), "B7 is not accepted by fixed B3 consumer");
        for (std::size_t size = 0; size != source->size(); ++size)
            Check(!b7::Read(std::span(*source).first(size)), "truncated B7 wire rejected");
        auto malformed = *source; malformed.push_back(0);
        Check(!b7::Read(malformed), "trailing B7 field rejected");
        const auto base = b7::Sprites[*b7::Identify(*source)].size() + 1;
        for (std::size_t offset : {0u, 1u, 14u, 16u, 20u, 24u, 28u, 29u, 30u, 31u,
                                  32u, 33u, 34u, 35u, 39u, 43u, 47u, 51u, 55u, 59u})
        {
            malformed = *source; malformed[base + offset] ^= 1;
            Check(!b7::Read(malformed), "changed fixed B7 contract rejected");
            FreshB7(); Send(malformed);
            Check(invalid == 1 && !Pending() && !loadCalls, "owned bad B7 wire never reaches engine resource callback");
        }
        FreshB7(); auto data = *source; Send(data);
        Check(received == 1 && Pending() == 1 && loadCalls == 1 && modelCalls == 1 && !ownerCalls,
            "B7 loads one sprite using shared emitter with world owner");
        Frame(10); Check(!emitted && !rngCalls, "strict emitter deadline retained");
        Frame(10.01f); auto value = Active();
        Check(emitted == 1 && balrog7Emitted == 1 && rngCalls == 4 && !Pending(), "one B7 emission consumes original RNG calls");
        Check(value.size == 40 && value.growth == 3 && value.die == 10.01f + .75f && value.alpha == 230,
            "B7-specific size, growth, lifetime and alpha");
        clockNow = 10.12f; DrawParticleEffects();
        Check(!binds.empty() && binds.front()[0] == (source == &normal ? 20 : 21) && binds.front()[1] == 0 &&
            modes.front() == 5 && vertices == 4 && !traceCalls && loadCalls == 1 && modelCalls == 1,
            "single-frame B7 quad with no frame resource loads or collision trace");
        clockNow = 11; DrawParticleEffects();
        Check(!particlePool.ActiveCount(), "ordinary pool retires expired B7 particle");
    }
    auto data = normal;
    FreshB7(); auto b3 = bcs_test::Decode(bcs_test::Normal); auto sparks = Packet();
    Send(data); Send(b3); Send(sparks); Frame(10.01f);
    Check(balrog7Emitted == 1 && balrog3Emitted == 1 && emitted == 3 && particlePool.ActiveCount() == 3,
        "B7, B3 and previous monster sparks coexist");
    for (const char* stage : {"load", "model", "time"})
    {
        FreshB7(); if (std::string_view(stage) != "time") resetAt = stage;
        Send(data); if (std::string_view(stage) == "time") { resetAt = stage; Frame(10.01f); }
        Check(!Pending() && !particlePool.ActiveCount(), "resource or time callback reset cancels B7 work");
    }
    FreshB7(); Send(data); resetRandom = true; Frame(10.01f);
    Check(!Pending() && !particlePool.ActiveCount() && !emitted, "B7 RNG reset cannot leave stale particle");
    FreshB7(); Send(data); reentryPacket = blue; reenterRandom = true; Frame(10.01f);
    Check(invalid == 1 && received == 1 && emitted == 1 && rngCalls == 4 && !Pending(),
        "B7 nested receive/update/draw during RNG cannot mutate active traversal");
    for (const char* stage : {"time", "local", "angles", "sprite", "mode", "cull", "begin", "color", "tex", "vertex", "end"})
    {
        FreshB7(); Send(data); Frame(10.01f); resetAt = stage; clockNow = 10.12f; DrawParticleEffects();
        Check(begins == ends && !particlePool.ActiveCount() && !Pending(),
            "B7 draw reset balances graphics callbacks and removes stale traversal");
    }
    FreshB7(); noModel = true; Send(data); Frame(10.01f);
    Check(received == 1 && invalid == 1 && !emitted && !rngCalls, "missing B7 model never emits replacement particle");
    FreshB7(); Send(data); samples = {10.01f, 10.02f, 10.03f}; sampleAt = 0; Frame(10.01f);
    auto independent = Active();
    Check(independent.born == 10.03f && independent.die == 10.01f + .75f, "B7 birth and emitter life use independent clocks");
    FreshB7(); b7Models[0].numframes = 4; Send(data); Frame(10.01f);
    Check(invalid == 1 && !emitted, "four-frame B3 model is rejected for B7");
    FreshB7(); engine.pfnRandomFloat = nullptr; Send(data);
    Check(invalid == 1 && !Pending() && !loadCalls, "missing B7 RNG is rejected before resource callbacks");
    FreshB7(); for (unsigned n = 0; n != 128; ++n) Send(data); Send(b3);
    Check(received == 128 && Pending() == 128 && exhausted == 1, "B7 shares bounded emitter pool with B3");
    FreshB7(); Send(data); for (unsigned n = 0; n != 1200; ++n) Seed(float(n)); Frame(10.01f);
    Check(!balrog7Emitted && !rngCalls && exhausted == 1 && !Pending(), "full particle pool consumes B7 attempt without allocation");
    FreshB7(); Send(data); Frame(10.01f); ResetParticleEffects();
    Check(!Pending() && !particlePool.ActiveCount(), "existing video/scene clear removes B7 storage");
    for (auto [radius, expected] : {std::pair{85.f,10}, {125.f,14}, {140.f,16}})
        Check(blast::Scale(radius) == expected, "B7 explosion scale uses x87 rounding then truncation");
    Check(blast::ActualLoss(1000, 992.75f) == 7 && blast::ActualLoss(1,2) == 0,
        "B7 record truncates nonnegative actual health loss");
    Check(blast::Damage({0,0,0}, {140,0,0}, 500, 140) == 0,
        "B7 blast excludes exact radius boundary");
}
void Oracle()
{
    std::string hex;
    while (std::cin >> hex)
    {
        FreshB7(); auto bytes = bcs_test::Decode(hex); Send(bytes); Frame(10.01f); auto p = Active();
        engine.pfnAngleVectors = [](const float*, float* forward, float* right, float* up)
        {
            for (unsigned i = 0; i != 3; ++i) { forward[i] = i == 0; right[i] = i == 1 ? -1.f : 0.f; up[i] = i == 2; }
        };
        std::cout << "{\"born\":" << p.born << ",\"ticks\":[";
        for (unsigned i = 0; i != 10; ++i)
        {
            constexpr double ages[]{0,.025,.05,.1,.2,.4,.6,.749,.75,.8};
            const float now = static_cast<float>(static_cast<double>(p.born) + ages[i]);
            const float previous = static_cast<float>(static_cast<double>(now) - .01);
            clockNow = now; b7::Tick(p, now, previous, 800, 1); ClearDraw();
            Slot slot; slot.particle = B7Particle{p}; slot.model = &b7Models[p.sprite]; slot.angles = {0,0,1};
            ParticleHost{epoch}.Draw(slot);
            std::cout << (i ? "," : "") << "{\"now\":" << now << ",\"size\":" << p.size << ",\"alpha\":" << p.alpha
                << ",\"die\":" << p.die << ",\"frame\":" << p.frame << ",\"origin\":[";
            for (unsigned a = 0; a != 3; ++a) std::cout << (a ? "," : "") << p.origin[a];
            std::cout << "],\"vertices\":[";
            for (std::size_t n = 0; n != positions.size(); ++n) std::cout << (n ? "," : "") << '[' << positions[n][0] << ',' << positions[n][1] << ',' << positions[n][2] << ']';
            std::cout << "],\"colors\":[";
            for (std::size_t n = 0; n != colors.size(); ++n) std::cout << (n ? "," : "") << '[' << colors[n][0] << ',' << colors[n][1] << ',' << colors[n][2] << ',' << colors[n][3] << ']';
            std::cout << "],\"modes\":[";
            for (std::size_t n = 0; n != modes.size(); ++n) std::cout << (n ? "," : "") << modes[n];
            std::cout << "]}";
        }
        std::cout << "]}\n";
    }
}
void TargetOracle()
{
    int contents, water, self, damage;
    std::uint32_t takeBits, distanceBits, radiusBits;
    while (std::cin >> contents >> water >> takeBits >> self >> distanceBits >> damage >> radiusBits)
    {
        const bool accept = blast::AcceptTarget(std::bit_cast<float>(takeBits), water, contents, self != 0);
        const float value = accept ? blast::Damage({0,0,0}, {std::bit_cast<float>(distanceBits),0,0}, damage, std::bit_cast<float>(radiusBits)) : 0.f;
        std::cout << int(accept) << ' ' << int(value != 0.f) << ' ' << std::bit_cast<std::uint32_t>(value) << '\n';
    }
}
}

#ifndef CSOL_BALROG7_PARTICLE_NO_MAIN
int main(int argc, char** argv)
{
    std::cout << std::setprecision(9);
    if (argc == 2 && std::string_view(argv[1]) == "--b7-original") { b7_test::Oracle(); return 0; }
    if (argc == 2 && std::string_view(argv[1]) == "--b7-target-original") { b7_test::TargetOracle(); return 0; }
    try
    {
        if (argc == 1) { b7_test::Cases(); bcs_test::Cases(); }
        return CsolPreviousParticleRegressionMain(argc, argv);
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}

#endif
