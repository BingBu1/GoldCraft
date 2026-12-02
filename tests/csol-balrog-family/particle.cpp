// SPDX-License-Identifier: GPL-3.0-or-later
// Compile the real production message, shared pools, drawing and lifecycle
// with the existing SDK fixture; retain every previous producer regression.
#define main CsolPreviousParticleRegressionMain
#include "../csol-teddy-sparks/client.cpp"
#undef main

namespace bcs_test
{
using namespace test;
namespace bcs = csol::balrog3_particles;
constexpr std::string_view Normal =
    "737072697465732f62616c726f6735737461636b2e7370720000005a004cffce0100000000f00001000ad7233ccdcccc3e30000000000a05e6ffd2d20000000000002041000000000000b040000040400000000000000000";
constexpr std::string_view Blue =
    "737072697465732f62616c726f6735737461636b5f626c75652e7370720000005ffaff3f000000000000f00001000ad7233ccdcccc3e30000000000a05e6ffd2d20000000000002041000000000000b040000040400000000000000000";
static_assert(sizeof(EmitterData) == sizeof(std::variant<spark::Emitter, smoke::Emitter, sliding::Emitter, meteor::Emitter>));
static_assert(sizeof(ParticleData) == sizeof(std::variant<std::monostate, spark::Particle, smoke::Particle, SlidingParticle, meteor::Particle>));
model_t bcsModels[2];
decltype(engine.pfnSPR_Load) previousLoad{};
decltype(engine.GetSpritePointer) previousModel{};
decltype(triangles.SpriteTexture) previousBind{};
std::vector<std::uint8_t> Decode(std::string_view text)
{
    std::vector<std::uint8_t> bytes;
    for (std::size_t i = 0; i < text.size(); i += 2)
        bytes.push_back(static_cast<std::uint8_t>(std::stoul(std::string(text.substr(i, 2)), nullptr, 16)));
    return bytes;
}
void FreshBcs()
{
    Fresh();
    balrog3Emitted = 0;
    for (auto& model : bcsModels) { model = {}; model.type = mod_sprite; model.numframes = 4; }
    previousLoad = engine.pfnSPR_Load;
    previousModel = engine.GetSpritePointer;
    previousBind = triangles.SpriteTexture;
    engine.pfnSPR_Load = [](const char* path)
    {
        if (std::string_view(path) == bcs::Sprites[0] || std::string_view(path) == bcs::Sprites[1])
        {
            ++loadCalls;
            ResetCallback("load");
            return std::string_view(path) == bcs::Sprites[0] ? 10 : 11;
        }
        return previousLoad(path);
    };
    engine.GetSpritePointer = [](int handle) -> const model_t*
    {
        if (handle == 10 || handle == 11)
        {
            ++modelCalls;
            ResetCallback("model");
            return noModel ? nullptr : &bcsModels[handle - 10];
        }
        return previousModel(handle);
    };
    triangles.SpriteTexture = [](model_t* model, int frame)
    {
        if (model == &bcsModels[0] || model == &bcsModels[1])
        {
            binds.push_back({model == &bcsModels[0] ? 10 : 11, frame});
            ResetCallback("sprite");
            return 1;
        }
        return previousBind(model, frame);
    };
}
bcs::Particle Active()
{
    bcs::Particle result;
    unsigned count{};
    auto visit = [&](const Slot& slot)
    {
        if (const auto* value = std::get_if<BcsParticle>(&slot.particle))
        {
            result = value->value;
            ++count;
        }
    };
    particlePool.VisitActive(visit);
    Check(count == 1, "exactly one actual BCS particle");
    return result;
}
void Cases()
{
    const auto normal = Decode(Normal), blue = Decode(Blue);
    Check(bcs::Read(normal).has_value() && bcs::Read(blue).has_value(), "original B3 normal and blue packets");
    for (const auto* packet : {&normal, &blue})
    {
        for (std::size_t size = 0; size != packet->size(); ++size)
            Check(!bcs::Read(std::span(*packet).first(size)), "truncated BCS rejected");
        auto tail = *packet;
        tail.push_back(0);
        Check(!bcs::Read(tail), "trailing bytes rejected");
        const std::size_t at = bcs::Sprites[*bcs::Identify(*packet)].size() + 1;
        for (std::size_t offset : {at, at+1, at+14, at+16, at+20, at+24, at+28, at+29,
            at+30, at+31, at+32, at+33, at+34, at+35, at+39, at+43, at+47, at+51, at+55, at+59})
        {
            auto malformed = *packet;
            malformed[offset] ^= 1;
            Check(!bcs::Read(malformed), "changed fixed BCS field rejected");
        }
    }
    for (const auto* packet : {&normal, &blue})
    {
        FreshBcs();
        auto data = *packet;
        Send(data);
        Check(Pending() == 1 && received == 1 && loadCalls == 1 && modelCalls == 1 && !ownerCalls,
            "world-owner BCS receiver uses shared emitter");
        Frame(10);
        Check(!emitted && !rngCalls, "strict original now greater than next");
        Frame(10.01f);
        Check(emitted == 1 && balrog3Emitted == 1 && !Pending() && rngCalls == 4 && !ownerCalls,
            "one original BCS emission and four RNG calls");
        const auto particle = Active();
        Check(particle.size == 10 && particle.alpha == 230 && particle.growth == 3 &&
            particle.gravity == 0 && particle.velocity == std::array<float,3>{0,0,30} &&
            particle.color == std::array<std::uint8_t,3>{255,210,210} &&
            particle.die == 10.01f + .4f, "original particle fields and lifetime");
        clockNow = 10.12f;
        DrawParticleEffects();
        Check(!binds.empty() && binds[0][0] == (packet == &normal ? 10 : 11) &&
            binds[0][1] == 1 && modes.front() == 5 && vertices == 4 &&
            colors[0][0] == 1.f && colors[0][1] == 210.f / 255.f &&
            colors[0][2] == 210.f / 255.f && !traceCalls,
            "BCS sprite, looping FPS10, direct RGB, renderMode5 and no collision");
    }
    FreshBcs();
    auto data = normal;
    Send(data);
    samples = {10.01f, 10.02f, 10.03f};
    sampleAt = 0;
    Frame(10.01f);
    const auto separateClocks = Active();
    Check(separateClocks.born == 10.03f && separateClocks.die == 10.01f + .4f,
        "factory birth and emitter lifetime retain separate samples");
    for (const char* stage : {"load", "model"})
    {
        FreshBcs();
        resetAt = stage;
        Send(data);
        Check(!Pending() && !particlePool.ActiveCount() && !received, "resource callback reset aborts BCS Add");
    }
    for (const char* stage : {"time"})
    {
        FreshBcs();
        Send(data);
        resetAt = stage;
        Frame(10.01f);
        Check(!Pending() && !particlePool.ActiveCount(), "clock reset aborts BCS frame");
    }
    FreshBcs();
    Send(data);
    resetRandom = true;
    Frame(10.01f);
    Check(!Pending() && !particlePool.ActiveCount() && !emitted, "RNG reset aborts BCS factory");
    FreshBcs();
    auto sparkPacket = Packet();
    Send(sparkPacket);
    Send(data);
    Frame(10.01f);
    Check(emitted == 2 && balrog3Emitted == 1 && Pending() == 1 && particlePool.ActiveCount() == 2,
        "BCS and existing sparks coexist in one pool");
    FreshBcs();
    for (unsigned i = 0; i != 128; ++i) Send(data);
    Send(sparkPacket);
    Check(Pending() == 128 && received == 128 && exhausted == 1 && loadCalls == 128,
        "BCS shares bounded emitter capacity and preserves overflow");
    FreshBcs();
    Send(data);
    Send(sparkPacket);
    for (unsigned i = 0; i != 1200; ++i) Seed(float(i));
    Frame(10.01f);
    Check(!balrog3Emitted && exhausted == 1 && !rngCalls &&
        emitters.Records()[0].remaining == 0 && emitters.Records()[1].remaining == 3,
        "full ordinary pool consumes BCS attempt and stops later emitters");
    FreshBcs();
    bcsModels[0].numframes = 3;
    Send(data);
    Frame(10.01f);
    Check(invalid == 1 && !emitted, "mismatched BCS sprite rejected without substitute");
    FreshBcs();
    Send(data);
    Frame(10.01f);
    ResetParticleEffects();
    Check(!Pending() && !particlePool.ActiveCount(), "video/scene cleanup clears shared BCS records and particles");
    FreshBcs();
    std::vector<std::uint8_t> other{7, 8, 9};
    Check(Send(other) == 73 && chainCalls == 1, "other TempEmit consumers retained");
}
void OriginalOracle()
{
    std::string hex;
    while (std::cin >> hex)
    {
        FreshBcs();
        auto bytes = Decode(hex);
        Send(bytes);
        Frame(10.01f);
        auto particle = Active();
        engine.pfnAngleVectors = [](const float*, float* forward, float* right, float* up)
        {
            for (unsigned i = 0; i != 3; ++i)
            { forward[i] = i == 0; right[i] = i == 1 ? -1.f : 0.f; up[i] = i == 2; }
        };
        std::cout << "{\"born\":" << particle.born << ",\"die\":" << particle.die << ",\"ticks\":[";
        for (unsigned i = 0; i != 7; ++i)
        {
            constexpr double ages[]{0, .025, .05, .1, .2, .3, .4};
            clockNow = static_cast<float>(static_cast<double>(particle.born) + ages[i]);
            const float previous = static_cast<float>(static_cast<double>(clockNow) - .01);
            bcs::Tick(particle, clockNow, previous, 800.f, 4);
            ClearDraw();
            Slot slot;
            slot.particle = BcsParticle{particle};
            slot.model = &bcsModels[particle.sprite];
            slot.angles = {0, 0, 1};
            ParticleHost{epoch}.Draw(slot);
            std::cout << (i ? "," : "") << "{\"now\":" << clockNow << ",\"previous\":" << previous
                << ",\"size\":" << particle.size << ",\"alpha\":" << particle.alpha
                << ",\"die\":" << particle.die << ",\"frame\":" << particle.frame << ",\"origin\":[";
            for (unsigned axis = 0; axis != 3; ++axis) std::cout << (axis ? "," : "") << particle.origin[axis];
            std::cout << "],\"vertices\":[";
            for (std::size_t n = 0; n != positions.size(); ++n)
                std::cout << (n ? "," : "") << '[' << positions[n][0] << ',' << positions[n][1] << ',' << positions[n][2] << ']';
            std::cout << "],\"colors\":[";
            for (std::size_t n = 0; n != colors.size(); ++n)
                std::cout << (n ? "," : "") << '[' << colors[n][0] << ',' << colors[n][1] << ',' << colors[n][2] << ',' << colors[n][3] << ']';
            std::cout << "],\"modes\":[";
            for (std::size_t n = 0; n != modes.size(); ++n) std::cout << (n ? "," : "") << modes[n];
            std::cout << "]}";
        }
        std::cout << "]}\n";
    }
}
}
#ifndef CSOL_BALROG_PARTICLE_NO_MAIN
int main(int argc, char** argv)
{
    std::cout << std::setprecision(9);
    if (argc == 2 && std::string_view(argv[1]) == "--bcs-original")
    { bcs_test::OriginalOracle(); return 0; }
    try
    {
        if (argc == 1) bcs_test::Cases();
        return CsolPreviousParticleRegressionMain(argc, argv);
    }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
#endif
