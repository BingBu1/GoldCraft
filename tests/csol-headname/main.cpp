// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/scenario/core/head_name.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace h = csol::client::head_name;
namespace
{
int checks;
struct Metrics
{
    // Deliberately unequal advance and ABC metrics catch approaches that
    // use the panel width or an assumed monospace cell to place each glyph.
    void GetCharABCwide(unsigned long face, int ch, int& a, int& b, int& c)
    {
        if (face != 13) std::abort();
        a = -1; b = ch > 127 ? 15 : 7; c = 2;
    }
    int GetCharacterWidth(unsigned long, int ch) { return ch > 127 ? 14 : 7; }
};
void Check(bool result, int line)
{
    if (!result) { std::fprintf(stderr, "head_name check failed at %d\n", line); std::exit(1); }
    ++checks;
}
#define VERIFY(...) Check((__VA_ARGS__), __LINE__)
}

int main()
{
    constexpr float nan = std::numeric_limits<float>::quiet_NaN();
    constexpr float inf = std::numeric_limits<float>::infinity();
    for (float v : {nan, inf, -inf, -1.f, 0.f, .9999f, 3.f, 2147483648.f})
        VERIFY(h::Select(v) == h::Mode::Off);
    for (float v : {1.f, 1.125f, 1.999f}) VERIFY(h::Select(v) == h::Mode::Name);
    for (float v : {2.f, 2.5f, 2.999f}) VERIFY(h::Select(v) == h::Mode::Mark);

    h::Roster r;
    for (int loop = 0; loop < 3; ++loop)
        for (int i = 1; i <= 32; ++i) VERIFY(r.Advance() == i);
    VERIFY(!r.Teammate(0, 1) && !r.Teammate(1, 33) && !r.Teammate(1, 2));
    for (int i = 0; i <= 255; ++i)
    {
        const auto slot = static_cast<unsigned char>(i);
        const unsigned char ct[]{slot,'C','T',0};
        const unsigned char t[]{slot,'T','E','R','R','O','R','I','S','T',0};
        const unsigned char dead[]{slot, 1 | 4};
        const unsigned char alive[]{slot, 4};
        const unsigned char freeSlot[]{slot, 'U','N','A','S','S','I','G','N','E','D',0};
        const unsigned char spec[]{slot,'S','P','E','C','T','A','T','O','R',0};
        if (!h::Valid(i))
        {
            VERIFY(!r.TeamInfo(ct, sizeof ct) && !r.ScoreAttrib(dead, 2));
            continue;
        }
        VERIFY(r.TeamInfo(ct, sizeof ct) == i);
        VERIFY(r.Teammate(1, i) == (i != 1));
        VERIFY(!r.Teammate(i, i));
        VERIFY(r.players[i].Track(19,19));
        VERIFY(r.ScoreAttrib(dead,2) == i && !r.Teammate(1,i));
        VERIFY(r.players[i].message == 0);
        r.ScoreAttrib(alive, 2);
        VERIFY(r.Teammate(1, i) == (i != 1));
        VERIFY(r.TeamInfo(t, sizeof t) == i && r.players[i].team == h::Team::Terrorist);
        VERIFY(!r.Teammate(1, i));
        for (const auto* name : {freeSlot, spec})
            VERIFY(r.TeamInfo(name, name == freeSlot ? sizeof freeSlot : sizeof spec) == i &&
                r.players[i].team == h::Team::None);
        VERIFY(r.TeamInfo(ct, sizeof ct - 1) == i && r.players[i].team == h::Team::None);
        r.TeamInfo(ct, sizeof ct);
    }
    for (int self = 1; self <= 32; ++self)
        for (int other = 1; other <= 32; ++other) VERIFY(r.Teammate(self,other) == (self != other));
    VERIFY(!r.TeamInfo(nullptr, 8) && !r.ScoreAttrib(nullptr, 2));
    const unsigned char slot2[]{2,1};
    VERIFY(!r.ScoreAttrib(slot2, 1) && !r.ScoreAttrib(slot2, 3) && r.Teammate(1,2));
    VERIFY(r.TeamInfo(slot2, 1) == 2 && !r.Teammate(1,2));
    r = {};
    VERIFY(!r.Teammate(1,3) && r.Advance() == 1);

    h::Player p;
    VERIFY(!p.Track(-1, -1) && !p.Track(0,0) && !p.Track(17,18));
    VERIFY(p.Track(18,18));
    for (int i = 1; i <= 61; ++i) VERIFY(p.Track(18,18+i));
    VERIFY(!p.Track(18,80) && !p.Track(18,81) && !p.Track(25,82));
    VERIFY(p.Track(83,83) && p.repeats == 0);
    p.ForgetPosition();
    VERIFY(!p.Track(83,84));
    h::GlyphRun run;
    Metrics metrics;
    run.Measure(L"同队测试_27", metrics, 13);
    VERIFY(run.count == 7 && run.width == 88 && run.TextOffset() == 44);
    VERIFY(run.advances[0] == 0 && run.advances[4] == 56 && run.advances[6] == 70);
    run.Measure(L"A&B&&C", metrics, 13);
    VERIFY(run.count == 4 && std::wstring_view(run.glyphs.data(), run.count) == L"AB&C");
    VERIFY(run.width == 32 && run.advances[3] == 21);
    run.Measure(L"&", metrics, 13);
    VERIFY(!run.count && run.width == 8);
    run.Measure(L"abc", metrics, 0);
    VERIFY(!run.count && !run.width);
    run.Measure(L"1234567890123456789012345678901", metrics, 13);
    VERIFY(run.count == 31 && run.width == 248);
    run.Measure(L"12345678901234567890123456789012", metrics, 13);
    VERIFY(!run.count && !run.width);
    int x{},y{};
    VERIFY(h::Anchor{-.99f,0}.Screen(800,600,0,x,y,true) && x == int((400.f + 400.f * -.99f) - 15.f));
    VERIFY(h::Anchor{-.988f,0}.Screen(800,600,0,x,y,true) && x == -10);
    VERIFY(h::Anchor{-.988f,0}.Screen(800,600,15,x,y) && x == -11);
    for (const auto [w,hgt] : std::array<std::array<int,2>,5>{{
        {800,600},{1280,720},{1365,767},{1920,1080},{3840,2160}}})
    {
        run.Measure(L"同队测试_27", metrics, 13);
        VERIFY(h::Anchor{}.Screen(w,hgt,run.TextOffset(),x,y) && x == w/2 - 44 && y == hgt/2);
        VERIFY(h::Anchor{}.Screen(w,hgt,0,x,y,true) && x == w/2 - 15 && y == hgt/2);
        VERIFY(h::Anchor{}.Screen(w,hgt,17,x,y) && x == (w/2)-17 && y == hgt/2);
        VERIFY(h::Anchor{.5f,-.5f}.Screen(w,hgt,15,x,y) &&
            x == int((w/2)*1.5f)-15 && y == int((hgt/2)*1.5f));
        VERIFY(h::Anchor{-1,1}.Screen(w,hgt,0,x,y) && x == 0 && y == 0);
        for (const auto bad : {inf,-inf,nan,1.01f,-1.01f})
        {
            VERIFY(!h::Anchor{bad,0}.Screen(w,hgt,0,x,y));
            VERIFY(!h::Anchor{0,bad}.Screen(w,hgt,0,x,y));
        }
    }
    VERIFY(!h::Anchor{}.Screen(1024,0,15,x,y) && !h::Anchor{}.Screen(-1,800,0,x,y));
    std::printf("PASS head_name %d checks\n",checks);
}
