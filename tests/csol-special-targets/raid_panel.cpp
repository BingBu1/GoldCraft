// SPDX-License-Identifier: GPL-3.0-or-later
#include "../../native/csol/client/scenario/core/raid_panel.hpp"
#include "../../native/csol/scenario/custom/raid_panel_images.hpp"
#include "../../native/csol/server/scenario/special/raid_rules.hpp"
#include <cstdio>
#include <cstdlib>
#include <limits>

namespace
{
using namespace csol::client::raid_panel;
using namespace csol::raid::prompt;

unsigned checks;
void Check(bool pass, int line)
{
    if (!pass)
    {
        std::fprintf(stderr, "raid panel check failed at %d\n", line);
        std::exit(1);
    }
    ++checks;
}
#define CHECK(...) Check((__VA_ARGS__), __LINE__)

void Packets()
{
    constexpr Frame keep{Page::Shield, 0, {}, 751};
    constexpr auto sample = Encode(keep);
    static_assert(sample == Body{253, 'R', 1, 1, 0, 0, 239, 2});
    Frame decoded = keep;
    for (unsigned i = 0; i < sample.size(); ++i)
        CHECK(Decode(std::span(sample).first(i), decoded) == (i < 2 ? Parse::Other : Parse::Invalid));
    std::array<std::uint8_t, 9> extra{253, 'R', 1};
    CHECK(Decode(extra, decoded) == Parse::Invalid);
    for (int offset : {0, 1, 2, 3, 4, 5, 7})
    {
        auto broken = sample;
        broken[offset] = 254;
        CHECK(Decode(broken, decoded) == (offset < 2 ? Parse::Other : Parse::Invalid));
        CHECK(decoded == keep);
    }
    for (int type = 0; type < 256; ++type)
    {
        for (int value = 0; value < 256; ++value)
        {
            const Frame f{Page(type), std::uint8_t(value)};
            const bool valid = type <= 12 && (type == 2 ? value > 0 && value <= 100 :
                type >= 3 && type <= 6 ? (value <= 100 || value == 255) : value == 0);
            decoded = keep;
            CHECK(Valid(f) == valid);
            CHECK(Decode(Encode(f), decoded) == (valid ? Parse::Accepted : Parse::Invalid));
            CHECK(decoded == (valid ? f : keep));
        }
    }
    for (int i = 0; i <= 12; ++i)
    {
        const auto p = Page(i);
        Frame f{p, std::uint8_t(p == Page::Weak ? 10 : 0)};
        for (unsigned reason = 0; reason < 256; ++reason)
        {
            f.reason = Reason(reason);
            const bool ok = reason == 0 || (reason <= 2 && p == Page::Blood) ||
                (reason == 3 && p == Page::Link) || (reason >= 4 && reason <= 6 && p == Page::Forge);
            CHECK(Valid(f) == ok);
            if (!ok) continue;
            CHECK(Decode(Encode(f), decoded) == Parse::Accepted && decoded == f);
            for (const auto key : {L"E", L"V", L"MOUSE4", L"KP_HOME"})
            {
                const auto lines = Describe(f, key);
                CHECK(lines.count >= (i == 0 ? 0 : 2) && lines.count <= 4);
                CHECK((i == 0) == !lines.count);
                bool foundKey = false, price = false;
                for (int k = 0; k < lines.count; ++k)
                {
                    std::wstring_view s(lines.text[k].data());
                    CHECK(!s.empty() && s.size() < lines.text[k].size() - 1);
                    foundKey |= s.find(key) != s.npos;
                    price |= s.find(L"50 战利品金币") != s.npos;
                }
                if (HasKey(p)) CHECK(foundKey);
                if (p == Page::Forge) CHECK(price);
            }
            f.elapsed = 0;
            CHECK(Valid(f) == (reason == 0 && (i == 1 || (i >= 8 && i <= 10))));
            f.elapsed = Idle;
        }
    }
}
void TimeAndInput()
{
    auto center = [](Frame f, std::wstring_view key, const wchar_t* expected)
    {
        CHECK(std::wstring_view(CenterText(f, key).data()) == expected);
    };
    center({Page::Shield}, L"E", L"");
    center({Page::Forge}, L"MOUSE4", L"MOUSE4");
    center({Page::Altar}, L"", L"?");
    center({Page::Weak, 99}, L"E", L"10");
    center({Page::Weak, 1}, L"E", L"1");
    center({Page::Occupied, 83}, L"E", L"83%");
    center({Page::Sidearm, NoBattery}, L"E", L"副武器");
    center({Page::Busy}, L"E", L"结算中");
    center({Page::Paying}, L"E", L"结算中");
    center({}, L"E", L"");
    CHECK(Duration(Page::Shield) == 1500 && Duration(Page::Forge) == 1200);
    CHECK(Held(Page::Altar, 1.f) == Idle && Held(Page::Shield, -1.f) == Idle);
    CHECK(Held(Page::Link, std::numeric_limits<float>::infinity()) == Idle);
    CHECK(Held(Page::Link, std::numeric_limits<float>::quiet_NaN()) == Idle);
    for (auto page : {Page::Shield, Page::Blood, Page::Link, Page::Forge})
    {
        const int max = Duration(page);
        CHECK(!Valid({page, 0, {}, std::uint16_t(max)}));
        CHECK(Held(page, max * .001f) == max - 1);
        int previous = 0;
        for (int ms = 0; ms < max; ++ms)
        {
            Display view{{page, 0, {}, std::uint16_t(ms)}, 3.};
            CHECK(Valid(view.frame));
            const int degrees = view.Degrees(3.);
            CHECK(degrees >= previous && degrees < 360);
            CHECK(view.Degrees(3.5) == std::min(359, (ms + 100) * 360 / max));
            CHECK(view.Degrees(3.01) >= degrees && !view.Visible(4.61) && !view.Visible(2.));
            view.frame.elapsed = Idle;
            CHECK(view.Degrees(3.1) == 0);
            previous = degrees;
        }
    }
    CHECK(Display{{Page::Weak, 100}, 3.}.Degrees(3.1) == 360);
    CHECK(Display{{Page::Carry, 25}, 3.}.Degrees(3.1) == 90);
    CHECK(Display{{Page::Lift, NoBattery}, 3.}.Degrees(3.1) == 0);
    Sender a{}, b{};
    CHECK(!a.Due({}, 100.f));
    a.Sent({Page::Lift, 87}, 1);
    CHECK(!a.Due(a.last, 1.79f) && a.Due(a.last, 1.81f) && a.Due({Page::Lift, 88}, 1.01f));
    CHECK(b.Due(a.last, 1.1f) && !b.Due({}, 1.1f));
    b.Sent({Page::Carry, 89}, 1.2f);
    CHECK(a.Due({Page::Occupied, 89}, 1.2f) && b.Due({}, 1.21f));
    a.Sent({}, 1.3f);
    CHECK(!a.Due({}, 100.f) && b.last.page == Page::Carry);
    using namespace csol::raid;
    Offer x{}, y{};
    x.Press(1.f);
    CHECK(!x.Release(1.1f) && x.selection == Deal::Blood);
    x.Press(2.f);
    CHECK(x.Release(2.1f) && x.selection == Deal::Link && y.selection == Deal::Blood);
    x.Press(3.f);
    CHECK(!x.Confirm(4.19f) && x.Confirm(4.21f) && !x.Release(4.22f));
    x.Press(5.f);
    CHECK(x.Release(5.1f) && x.selection == Deal::Forge);
    x.Press(13.1f);
    CHECK(x.selection == Deal::Blood && !x.Release(13.2f));
}
void Geometry()
{
    CHECK(Images.size() == 12);
    for (auto h : {480, 720, 768, 1080, 1440, 2160})
    {
        const auto shape = Position(h);
        CHECK(shape.background.x == 10 && shape.background.y == h - 305);
        CHECK(shape.ring.x == 21 && shape.ring.y == h - 332);
        CHECK(shape.label.x == 29 && shape.label.y == h - 253 && shape.label.w == 230 && shape.label.h == 62);
        CHECK(shape.key.x + 15 == shape.ring.x + 38 && shape.key.y + 15 == shape.ring.y + 38);
    }
    std::array<unsigned char, 278 * 154> pixels{};
    for (int n = 0; n < 9; ++n)
    {
        const auto part = Slice({0, 0, 278, 154}, n);
        CHECK(Images[n].width == (part.w > 24 ? 1 : 24) && Images[n].height == (part.h > 24 ? 1 : 24));
        CHECK(part.x >= 0 && part.x + part.w <= 278 && part.y >= 0 && part.y + part.h <= 154);
        for (int y = part.y; y < part.y + part.h; ++y)
            for (int x = part.x; x < part.x + part.w; ++x) ++pixels[y * 278 + x];
    }
    CHECK(std::all_of(pixels.begin(), pixels.end(), [](auto v) { return v == 1; }));
    const auto ends = Endpoints();
    CHECK(ends[0].y == 0 && ends[90].x == 0 && ends[180].y == 76 && ends[270].x == 76);
    CHECK(!Sector(-1, ends).count && !Sector(0, ends).count && !Sector(360, ends).count);
    int previous = 0;
    for (int i = 1; i < 360; ++i)
    {
        const auto fan = Sector(i, ends);
        CHECK(fan.count >= 2 && fan.count <= int(fan.edges.size()));
        int twice = 0;
        for (int k = 1; k < fan.count; ++k)
        {
            auto a = fan.edges[k - 1], b = fan.edges[k];
            const int t = (b.x - 38) * (a.y - 38) - (a.x - 38) * (b.y - 38);
            CHECK(t > 0);
            twice += t;
        }
        CHECK(twice >= previous && twice < 2 * 76 * 76);
        if (i % 45 == 0) CHECK(twice == 2 * 76 * 76 * i / 360);
        previous = twice;
    }
}
}
int main()
{
    Packets();
    TimeAndInput();
    Geometry();
    std::printf("raid panel: %u checks passed\n", checks);
}
